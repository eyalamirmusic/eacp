#include "ShaderCompiler.h"

#include "Backends.h"

#include <eacp/Core/App/Args.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/StdPath.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/GPU/Codegen/OverrideValues.h>
#include <eacp/GPU/Codegen/ShaderBuilder.h>
#include <eacp/GPU/Codegen/ShaderSets.h>
#include <eacp/GPU/Shader/CompilationInfo.h>
#include <eacp/GPU/Shader/PrecompiledD3D12.h>
#include <eacp/GPU/Shader/PrecompiledNames.h>
#include <eacp/GPU/Shader/ShaderCompilation.h>

#include <exception>
#include <functional>
#include <map>
#include <memory>

namespace eacp::GPU::ShaderCompiler
{
namespace
{
using Detail::Blob;
using Detail::MetalSdk;
using Precompiled::D3D12Format;

constexpr auto noShaderSetsError =
    "no shader sets: write EACP_SHADER_SET() { visit<MyShader>(); } "
    "(eacp/GPU/Codegen/ShaderSets.h) in a translation unit listed in "
    "eacp_add_precompiled_shaders' SOURCES";

// The compiler each blob format goes through, the settings key that format is
// recorded under, and the parser for what the compiler prints.
struct OfflineCompiler
{
    std::string_view format;
    std::string_view name;
    CompilationInfo (*parseLog)(const CompileLog& log);
};

constexpr auto metalCompiler = OfflineCompiler {"metal", "Metal", parseMetalLog};
constexpr auto fxcCompiler = OfflineCompiler {"dxbc", "FXC", parseFxcLog};
constexpr auto dxcCompiler = OfflineCompiler {"dxil", "DXC", parseDxcLog};
constexpr auto glslangCompiler =
    OfflineCompiler {"spirv", "glslang", parseGlslangLog};

struct MetalPlan
{
    MetalSdk sdk;
    std::string minimumOs;
};

// "<sdk>=<version>" names one SDK; a bare version names every one.
std::optional<std::string> minimumOsFor(const Options& options, const MetalSdk& sdk)
{
    auto chosen = std::optional<std::string> {};

    for (const auto& entry: options.metalMinimumOs)
    {
        auto equals = entry.find('=');

        if (equals == std::string::npos)
            chosen = entry;
        else if (std::string_view {entry}.substr(0, equals) == sdk.name)
            return entry.substr(equals + 1);
    }

    return chosen;
}

std::optional<std::string> invalidMinimumOs(const Options& options)
{
    for (const auto& entry: options.metalMinimumOs)
    {
        auto equals = entry.find('=');
        auto version =
            equals == std::string::npos ? entry : entry.substr(equals + 1);

        if (equals != std::string::npos
            && !Detail::findMetalSdk(entry.substr(0, equals)))
            return Strings::concat("--metal-min-os names no SDK called '",
                                   entry.substr(0, equals),
                                   "'");

        if (!Detail::isValidOsVersion(version))
            return Strings::concat(
                "--metal-min-os needs a version such as 11.0, not '", entry, "'");
    }

    return std::nullopt;
}

std::string describeShader(int set, int graph, const ShaderGraph& shader)
{
    return Strings::concat("shader set ",
                           set + 1,
                           ", graph ",
                           graph + 1,
                           " (",
                           shader.isCompute() ? "compute kernel" : "render shader",
                           ")");
}

std::string describeOverrides(const OverrideValues& overrides)
{
    auto text = std::string {"overrides "};

    for (const auto& entry: overrides.entries())
    {
        if (&entry != &overrides.entries().front())
            text += ", ";

        text += Strings::concat(entry.name, "=", hlslLiteralOf(entry.value));
    }

    return text;
}

FilePath absolutePathOf(const FilePath& path)
{
    auto error = std::error_code {};
    auto absolute = std::filesystem::absolute(toStdPath(path), error);

    if (error)
        return path;

    return FilePath {absolute.lexically_normal()};
}

bool isBlobKey(std::string_view text)
{
    auto value = Strings::parseHex(text);
    return value && Strings::formatHex(*value) == text;
}

// <key>.<anything>.metallib, .dxbc, .dxil or .spv, or <key>.shader: a name
// this compiler writes.
bool isBlobName(std::string_view name)
{
    constexpr auto keyLength = std::size_t {16};

    if (name.size() <= keyLength || name[keyLength] != '.'
        || !isBlobKey(name.substr(0, keyLength)))
        return false;

    return name.ends_with(".metallib") || name.ends_with(".dxbc")
           || name.ends_with(".dxil") || name.ends_with(".spv")
           || name.ends_with(Precompiled::declarationSuffix);
}

using CompilerSettings = std::map<std::string, std::string, std::less<>>;

CompilerSettings parseSettings(const std::string& text)
{
    auto settings = CompilerSettings {};
    auto start = std::size_t {0};

    while (start < text.size())
    {
        auto end = text.find('\n', start);

        if (end == std::string::npos)
            end = text.size();

        auto line = std::string_view {text}.substr(start, end - start);
        auto colon = line.find(": ");

        if (colon != std::string_view::npos)
            settings.emplace(line.substr(0, colon), line.substr(colon + 2));

        start = end + 1;
    }

    return settings;
}

std::string settingsTextOf(const CompilerSettings& settings)
{
    auto text = std::string {};

    for (const auto& [format, value]: settings)
        text += Strings::concat(format, ": ", value, "\n");

    return text;
}

std::string dxcSettingsOf(const std::string& version,
                          const Vector<std::string>& arguments)
{
    auto text = Strings::concat("dxc ", version);

    for (const auto& argument: arguments)
        text += Strings::concat(" ", argument);

    return text;
}

std::string manifestTextOf(const Report& report)
{
    auto text = std::string {};

    for (const auto& blob: report.blobs)
        text += blob.str() + "\n";

    for (const auto& declaration: report.declarations)
        text += declaration.str() + "\n";

    return text;
}

class CompileSession
{
public:
    CompileSession(const Options& optionsToUse, Report& reportToUse)
        : options(optionsToUse)
        , report(reportToUse)
        , outputDirectory(absolutePathOf(optionsToUse.outputDirectory))
    {
    }

    bool prepare()
    {
        if (options.outputDirectory.empty())
            return fail("--out names no directory");

        if (!Files::createDirectories(outputDirectory))
            return fail("cannot create " + outputDirectory.str());

        if (options.metal && !prepareMetal())
            return false;

        if (options.dxbc && !Detail::isDxbcAvailable())
            return fail(
                "DXBC can only be compiled on a Windows host; pass --no-dxbc");

        if (options.dxbc)
            settings["dxbc"] = Strings::concat(
                "fxc ", Fxc::optimizationName(options.fxcOptimization));

        if (options.dxil && !prepareDxil())
            return false;

        if (options.spirv)
        {
            spirvTargets = Detail::spirvTargets();

            if (spirvTargets.empty())
                return fail("this build of the shader compiler has no SPIR-V "
                            "compiler (EACP_BUILD_SPIRV is off); pass --no-spirv");
        }

        recorded = parseSettings(Files::readFile(settingsPath()));
        return true;
    }

    // A shader at its defaults compiles for every backend. With other override
    // values only D3D12 compiles again, since Metal and Vulkan specialise the
    // one blob at load; the values are checked against the shader everywhere.
    void visit(int set,
               int graph,
               const ShaderGraph& shader,
               const OverrideValues& overrides)
    {
        if (failed())
            return;

        current = describeShader(set, graph, shader);
        currentShaderName = shader.shaderName();

        if (currentShaderName.empty())
            currentShaderName = current;

        if (overrides.entries().empty())
        {
            visitAtDefaults(shader);
            return;
        }

        const auto resolved = resolveOverrides(shader, overrides);
        current += Strings::concat(" with ", describeOverrides(overrides));

        if (!resolved.isValid())
        {
            fail(Strings::concat(current, " refuses them: ", resolved.error));
            return;
        }

        if (resolved.specialized.isEmpty())
        {
            visitAtDefaults(shader);
            return;
        }

        if (options.dxbc || options.dxil)
            forEachRayQueryPath(shader,
                                [&](const ShaderGraph& form)
                                { compileD3D12(form, resolved.specialized); });
    }

    // A shader that traces rays compiles twice: as written, for a device with
    // ray queries, and with its queries lowered to the compute fallback's walk
    // (ShaderGraph::withRayQueriesLowered), for one without or with the
    // fallback forced. A program looks both up by their text.
    template <typename Compile>
    static void forEachRayQueryPath(const ShaderGraph& shader, Compile&& compile)
    {
        compile(shader);

        if (shader.usesRayQueries())
            compile(shader.withRayQueriesLowered());
    }

    void visitAtDefaults(const ShaderGraph& shader)
    {
        currentHasBlobs = false;

        forEachRayQueryPath(shader,
                            [&](const ShaderGraph& form)
                            {
                                if (options.metal && !failed())
                                    compileMetal(form);

                                if ((options.dxbc || options.dxil) && !failed())
                                    compileD3D12(form, {});

                                if (options.spirv && !failed())
                                    compileSpirv(form);
                            });

        if (currentHasBlobs && !failed())
            declare(shader.shaderName());
    }

    // Deletes every blob in the output directory this run did not list, so the
    // directory holds exactly what the manifest names. Only after a run that
    // succeeded: a failed one has no list to mirror.
    void removeSupersededBlobs()
    {
        auto listed = Vector<std::string> {};

        for (const auto& blob: report.blobs)
            listed.add(blob.fileName());

        for (const auto& declaration: report.declarations)
            listed.add(declaration.fileName());

        for (const auto& file: Files::listFiles(outputDirectory))
        {
            if (!isBlobName(file.fileName()) || listed.contains(file.fileName()))
                continue;

            if (Files::removeFile(file))
            {
                report.removed.add(file);
                note("removed  " + file.str());
            }
        }
    }

    bool failed() const { return !report.error.empty(); }

    bool fail(std::string error)
    {
        report.error = std::move(error);
        return false;
    }

    void writeSettings()
    {
        try
        {
            Files::writeFileAtomically(settingsPath(), settingsTextOf(settings));
        }
        catch (const std::exception& error)
        {
            fail(Strings::concat(
                "cannot write ", settingsPath().str(), ": ", error.what()));
        }
    }

private:
    FilePath settingsPath() const
    {
        return outputDirectory / std::string {settingsFileName};
    }

    // A format with no settings is current by its name alone.
    bool isCurrent(std::string_view format) const
    {
        auto now = settings.find(format);

        if (now == settings.end())
            return true;

        auto before = recorded.find(format);
        return before != recorded.end() && before->second == now->second;
    }

    bool prepareDxil()
    {
        if (!Platform::isWindows())
            return fail(
                "DXIL can only be compiled on a Windows host; leave out --dxc");

        if (options.dxcDirectory.empty())
            return fail("DXIL needs DXC: pass --dxc <dir>, the folder holding "
                        "dxcompiler.dll");

        dxil = std::make_unique<Detail::DxilCompiler>(options.dxcDirectory,
                                                      options.dxcArguments);

        if (!dxil->isValid())
            return fail(Strings::concat(
                "cannot load DXC from ",
                options.dxcDirectory.str(),
                ": ",
                dxil->error(),
                ". --dxc has to name a folder holding dxcompiler.dll, such as a "
                "DirectX Shader Compiler release's bin/x64 or bin/arm64"));

        settings["dxil"] = dxcSettingsOf(dxil->version(), options.dxcArguments);
        return true;
    }

    bool prepareMetal()
    {
        if (auto invalid = invalidMinimumOs(options))
            return fail(*invalid);

        for (const auto& name: options.metalSdks)
        {
            auto sdk = Detail::findMetalSdk(name);

            if (!sdk)
                return fail(Strings::concat(
                    "--metal-sdk must be macosx, iphoneos or iphonesimulator, not '",
                    name,
                    "'"));

            if (!Detail::probeMetalToolchain(sdk->name))
                return fail(Strings::concat(
                    "the Metal compiler for the ",
                    sdk->name,
                    " SDK cannot run (`xcrun -sdk ",
                    sdk->name,
                    " metal --version` failed). Install it with `xcodebuild "
                    "-downloadComponent MetalToolchain`, or pass --no-metal"));

            auto minimumOs =
                minimumOsFor(options, *sdk).value_or(sdk->defaultMinimumOs);
            metalPlans.add(MetalPlan {*sdk, std::move(minimumOs)});
        }

        return true;
    }

    void compileMetal(const ShaderGraph& shader)
    {
        auto text = buildShader(shader, ShaderBackend::Metal).source.source;

        if (text.empty())
            return;

        auto key = Precompiled::keyFor(text);
        auto bfloat = shader.usesPackedSimdMatrix(SimdMatrixElement::BFloat16);
        auto rayQueries = text.find("metal_raytracing") != std::string::npos;

        for (const auto& plan: metalPlans)
        {
            auto target =
                Detail::metalTargetFor(plan.sdk, plan.minimumOs, bfloat, rayQueries);

            produce(Precompiled::resourceName(key, plan.sdk.suffix),
                    Strings::concat(target.sdk.name, " ", target.languageStandard),
                    metalCompiler,
                    [&] { return Detail::compileMetal(target, text); });
        }
    }

    // The empty set is the source as emitted; any other is the same source
    // with that set's EACP_OVERRIDE_<id> defines, under its variant key.
    void compileD3D12(const ShaderGraph& shader, const PipelineConstants& constants)
    {
        auto generated = buildShader(shader, ShaderBackend::DirectX).source;

        if (generated.source.empty())
            return;

        auto key =
            Precompiled::variantKeyFor(Precompiled::keyFor(generated), constants);
        auto defines = hlslDefinesFor(constants);

        // FXC has no ray queries: such a program is DXIL alone, at Shader
        // Model 6.5 (Dxil-Windows.cpp).
        const auto withDxbc = options.dxbc && !generated.usesRayQueries;

        auto stage = [&](ShaderStage shaderStage,
                         const std::string& entry,
                         const char* fxcProfile)
        {
            if (withDxbc)
                produce(
                    Precompiled::resourceName(
                        key,
                        Precompiled::d3d12Suffix(D3D12Format::dxbc, shaderStage)),
                    fxcProfile,
                    fxcCompiler,
                    [&]
                    {
                        return Detail::compileDxbc(generated.source,
                                                   entry,
                                                   fxcProfile,
                                                   options.fxcOptimization,
                                                   defines);
                    });

            if (options.dxil)
                produce(
                    Precompiled::resourceName(
                        key,
                        Precompiled::d3d12Suffix(D3D12Format::dxil, shaderStage)),
                    "DXIL",
                    dxcCompiler,
                    [&]
                    {
                        return dxil->compile(
                            generated.source, entry, shaderStage, defines);
                    });
        };

        if (generated.isCompute())
        {
            stage(ShaderStage::Compute, generated.computeEntry, "cs_5_0");
            return;
        }

        stage(ShaderStage::Vertex, generated.vertexEntry, "vs_5_0");

        if (generated.hasFragment())
            stage(ShaderStage::Fragment, generated.fragmentEntry, "ps_5_0");
    }

    void compileSpirv(const ShaderGraph& shader)
    {
        auto generated = buildShader(shader, ShaderBackend::Vulkan).source;

        if (generated.source.empty())
            return;

        auto key = Precompiled::keyFor(generated);

        for (auto target: spirvTargets)
        {
            auto stage = [&](Spirv::Stage spirvStage)
            {
                produce(Precompiled::spirvResourceName(key, target, spirvStage),
                        Strings::concat(Spirv::targetName(target),
                                        Precompiled::spirvStageSuffix(spirvStage)),
                        glslangCompiler,
                        [&]
                        {
                            return Detail::compileSpirv(
                                spirvStage, target, generated.source);
                        });
            };

            if (generated.isCompute())
            {
                stage(Spirv::Stage::Compute);
                continue;
            }

            stage(Spirv::Stage::Vertex);

            if (generated.hasFragment())
                stage(Spirv::Stage::Fragment);
        }
    }

    void produce(const std::string& fileName,
                 const std::string& what,
                 const OfflineCompiler& compiler,
                 const std::function<Blob()>& compileBlob)
    {
        if (failed())
            return;

        currentHasBlobs = true;

        auto path = outputDirectory / fileName;

        if (report.blobs.contains(path))
            return;

        if (Files::isFile(path) && isCurrent(compiler.format))
        {
            report.blobs.add(path);
            note("present  " + path.str());
            return;
        }

        auto blob = compileBlob();

        if (!isCleanCompile(blob, compiler, what))
            return;

        try
        {
            Files::writeFileAtomically(path, blob.bytes);
        }
        catch (const std::exception& error)
        {
            fail(Strings::concat("cannot write ", path.str(), ": ", error.what()));
            return;
        }

        report.blobs.add(path);
        report.compiled.add(path);
        note("compiled " + path.str());
    }

    void declare(const std::string& shaderName)
    {
        if (shaderName.empty())
            return;

        auto path = outputDirectory / Precompiled::declarationName(shaderName);

        if (report.declarations.contains(path))
            return;

        if (Files::readFile(path) != shaderName)
        {
            try
            {
                Files::writeFileAtomically(path, std::string_view {shaderName});
            }
            catch (const std::exception& error)
            {
                fail(Strings::concat(
                    "cannot write ", path.str(), ": ", error.what()));
                return;
            }
        }

        report.declarations.add(path);
    }

    // Hands the compile to the shader compilation handler, and fails the run on
    // an error, or on a warning under Options::warningsAsErrors.
    bool isCleanCompile(const Blob& blob,
                        const OfflineCompiler& compiler,
                        const std::string& what)
    {
        auto compilation = ShaderCompilation {};
        compilation.shaderName = currentShaderName;
        compilation.info = compiler.parseLog({blob.log, {}, !blob.succeeded});
        compilation.compiler = compiler.name;
        GPU::Detail::handleShaderCompilation(compilation);

        if (!blob.succeeded)
        {
            auto log = blob.log.empty()
                           ? std::string {"the compiler reported nothing"}
                           : blob.log;
            return fail(
                Strings::concat(current, " did not compile for ", what, ":\n", log));
        }

        if (!options.warningsAsErrors || !compilation.info.hasWarnings())
            return true;

        return fail(
            Strings::concat(current,
                            " compiled with warnings for ",
                            what,
                            ", which are errors here "
                            "(EACP_SHADER_WARNINGS_AS_ERRORS):\n",
                            describeShaderCompilationDiagnostics(compilation)));
    }

    void note(std::string_view line) const
    {
        if (options.verbose)
            Console::print(line);
    }

    const Options& options;
    Report& report;
    FilePath outputDirectory;
    Vector<MetalPlan> metalPlans;
    Vector<Spirv::Target> spirvTargets;
    std::unique_ptr<Detail::DxilCompiler> dxil;
    CompilerSettings settings;
    CompilerSettings recorded;
    std::string current;
    std::string currentShaderName;
    bool currentHasBlobs = false;
};

void writeManifest(const Options& options, Report& report)
{
    if (options.manifest.empty())
        return;

    auto manifest = absolutePathOf(options.manifest);

    try
    {
        Files::createDirectories(manifest.parentDirectory());
        Files::writeFile(manifest, std::string_view {manifestTextOf(report)});
    }
    catch (const std::exception& error)
    {
        report.error =
            Strings::concat("cannot write ", manifest.str(), ": ", error.what());
    }
}

// A failed run leaves no manifest, so nothing downstream mistakes the last
// good one for this run's.
void removeManifest(const Options& options)
{
    if (!options.manifest.empty())
        Files::removeFile(options.manifest);
}
} // namespace

bool Report::succeeded() const
{
    return error.empty();
}

bool isSpirvAvailable()
{
    return !Detail::spirvTargets().empty();
}

bool isMetalToolchainAvailable(std::string_view sdk)
{
    return Detail::probeMetalToolchain(sdk);
}

std::string keyFor(std::string_view source)
{
    return Precompiled::keyFor(source);
}

void ShaderSet::operator()(const ShaderVariantVisitor& visitor) const
{
    variants(visitor);
}

ShaderSet::VariantSource ShaderSet::withDefaultsOnly(GraphSource graphs)
{
    return [graphs = std::move(graphs)](const ShaderVariantVisitor& visitor)
    {
        graphs([&visitor](const ShaderGraph& graph)
               { visitor(graph, OverrideValues {}); });
    };
}

Vector<ShaderSet> registeredSets()
{
    auto sets = Vector<ShaderSet> {};

    for (const auto* set: ShaderSets::registered())
        sets.add([set](const ShaderVariantVisitor& visitor)
                 { set->runWithOverrides(visitor); });

    return sets;
}

Report compile(const Options& options, const Vector<ShaderSet>& sets)
{
    auto report = Report {};
    auto session = CompileSession {options, report};

    if (sets.empty())
    {
        session.fail(noShaderSetsError);
        removeManifest(options);
        return report;
    }

    try
    {
        if (session.prepare())
        {
            for (auto set = 0; set < sets.size(); ++set)
            {
                auto graph = -1;
                sets[set](
                    [&](const ShaderGraph& shader, const OverrideValues& overrides)
                    {
                        if (overrides.entries().empty() || graph < 0)
                            ++graph;

                        session.visit(set, graph, shader, overrides);
                    });
            }
        }
    }
    catch (const std::exception& error)
    {
        session.fail(Strings::concat("the shader compiler stopped: ", error.what()));
    }

    if (report.succeeded())
    {
        session.removeSupersededBlobs();
        session.writeSettings();
        writeManifest(options, report);
    }
    else
        removeManifest(options);

    return report;
}

Report compile(const Options& options)
{
    return compile(options, registeredSets());
}

int run(const Options& options, const Vector<ShaderSet>& sets)
{
    auto report = compile(options, sets);

    if (!report.succeeded())
    {
        Console::printError("eacp shader compiler: " + report.error);
        return 1;
    }

    if (options.verbose)
        Console::print(Strings::concat(report.blobs.size(),
                                       " shader blobs, ",
                                       report.compiled.size(),
                                       " compiled this run, ",
                                       report.removed.size(),
                                       " superseded removed"));

    return 0;
}

int run(const Options& options)
{
    return run(options, registeredSets());
}

int runMain(int argc, const char* const* argv, const Vector<ShaderSet>& sets)
{
    auto options = Options {};
    auto noMetal = false;
    auto noDxbc = false;
    auto noSpirv = false;
    auto fxcOptimization =
        std::string {Fxc::optimizationName(options.fxcOptimization)};

    auto cli = Args::Parser {
        "ShaderCompiler",
        "Compiles an app's shaders ahead of time into blobs for ResEmbed."};

    cli.option("--out", options.outputDirectory, "the directory the blobs go in")
        .hint("<dir>")
        .required();
    cli.option("--manifest", options.manifest, "the list of blobs, one per line")
        .hint("<file>");
    cli.option("--metal-sdk", options.metalSdks, "an SDK to build a metallib for")
        .choices({"macosx", "iphoneos", "iphonesimulator"})
        .unique();
    cli.option("--metal-min-os",
               options.metalMinimumOs,
               "the oldest OS a metallib loads on, as <version> or <sdk>=<version>")
        .hint("<version>")
        .defaultText("macosx=11.0, iphoneos=15.0, iphonesimulator=15.0");
    cli.flag("--no-metal", noMetal, "build no metallib");
    cli.flag("--no-dxbc", noDxbc, "build no DXBC");
    cli.option(
           "--fxc-optimization", fxcOptimization, "the level FXC compiles DXBC at")
        .choices({"default", "skip", "0", "1", "2", "3"});
    cli.option("--dxc",
               options.dxcDirectory,
               "compile DXIL too, with the dxcompiler.dll in this folder")
        .hint("<dir>");
    cli.flag("--no-spirv", noSpirv, "build no SPIR-V");
    cli.flag("--warnings-as-errors",
             options.warningsAsErrors,
             "fail on a shader compiler warning");
    cli.flag("--verbose", options.verbose, "print every blob");

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    setShaderCompilationHandler(
        [warningsAsErrors =
             options.warningsAsErrors](const ShaderCompilation& compilation)
        {
            if (!warningsAsErrors && !compilation.info.hasErrors())
                printShaderCompilationDiagnostics(compilation);
        });

    options.fxcOptimization =
        Fxc::parseOptimization(fxcOptimization).value_or(options.fxcOptimization);

    options.metal = options.metal && !noMetal;
    options.dxbc = options.dxbc && !noDxbc;
    options.dxil = !options.dxcDirectory.empty();
    options.spirv = options.spirv && !noSpirv;

    return run(options, sets);
}

int runMain(int argc, const char* const* argv)
{
    return runMain(argc, argv, registeredSets());
}
} // namespace eacp::GPU::ShaderCompiler
