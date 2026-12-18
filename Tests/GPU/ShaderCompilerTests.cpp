#include "CodegenCommon.h"
#include "DxcCommon.h"

#include <eacp/Core/App/Args.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Hash.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/GPU/Codegen/ComputeKernel.h>
#include <eacp/GPU/Codegen/ShaderSets.h>
#include <eacp/GPU/Shader/PrecompiledD3D12.h>
#include <eacp/GPU/Shader/PrecompiledNames.h>
#include <eacp/GPU/ShaderCompiler/Backends.h>
#include <eacp/GPU/ShaderCompiler/ShaderCompiler.h>

#include <ShaderWarningsAsErrors.h>

// The build-time compiler over a triangle and a kernel, into a scratch
// directory. Metal needs the Xcode Metal Toolchain, which CI's runners and a
// fresh Xcode lack, so its blobs are asserted only where the compiler runs.

namespace ShaderCompilerTests
{
using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

ShaderBuilder recordTriangle()
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto color = builder.vertexInput<Float3>();
    auto varyingColor = builder.varying(color);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(varyingColor, 1.0f));

    return builder;
}

struct DoublingKernel final : ComputeKernel
{
    DoublingKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * 2.f);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};

struct NegatingKernel final : ComputeKernel
{
    NegatingKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, -input[i]);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};

// A constructor argument the graph bakes in, so each factor is its own shader.
struct ScalingKernel final : ComputeKernel
{
    explicit ScalingKernel(float factorToUse)
        : factor(factorToUse)
    {
        compile();
    }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * factor);
    }

    float factor;
    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};

// visit() is protected, so the overload checks go through a set that opens it.
struct VisitProbe final : ShaderSetDefinition
{
    void define() const override {}

    using ShaderSetDefinition::visit;
};

template <typename... Shaders>
concept VisitsBuiltWithNoArguments =
    requires(const VisitProbe& set) { set.visit<Shaders...>(); };

template <typename Shader, typename... Args>
concept VisitsBuiltFrom = requires(const VisitProbe& set, Args&&... args) {
    set.visit<Shader>(std::forward<Args>(args)...);
};

static_assert(VisitsBuiltWithNoArguments<DoublingKernel>);
static_assert(VisitsBuiltWithNoArguments<DoublingKernel, NegatingKernel>);
static_assert(VisitsBuiltFrom<ScalingKernel, float>);
static_assert(!VisitsBuiltFrom<ScalingKernel, const char*>);
static_assert(!VisitsBuiltFrom<DoublingKernel, float>);

// With no arguments a kernel that needs one still picks the pack form, never
// the constructing one, so its static_assert is the error the caller sees.
static_assert(VisitsBuiltWithNoArguments<ScalingKernel>);

std::string keyOf(const ShaderGraph& graph, ShaderBackend backend)
{
    return Strings::formatHex(
        Hashing::fnv1a64(buildShader(graph, backend).source.source));
}

bool metalCompilerRuns()
{
    return Platform::isMac() && ShaderCompiler::isMetalToolchainAvailable("macosx");
}

ShaderCompiler::Options optionsFor(const TemporaryFile& directory)
{
    auto options = ShaderCompiler::Options {};
    options.outputDirectory = directory.path() / "blobs";
    options.manifest = directory.path() / "shaders.manifest";
    options.metal = metalCompilerRuns();
    return options;
}

Vector<std::string> linesOf(const std::string& text)
{
    auto lines = Vector<std::string> {};
    Strings::forEachLine(
        text, [&](std::string_view line) { lines.add(std::string {line}); });
    return lines;
}

// Every name the contract gives the triangle and the kernels, for the dialects
// this host compiles.
Vector<std::string> expectedBlobNames(const ShaderCompiler::Options& options,
                                      const Vector<const ShaderGraph*>& kernels)
{
    auto triangle = recordTriangle();
    auto names = Vector<std::string> {};

    if (options.metal)
    {
        names.add(keyOf(triangle.graph(), ShaderBackend::Metal) + ".metallib");

        for (auto* kernel: kernels)
            names.add(keyOf(*kernel, ShaderBackend::Metal) + ".metallib");
    }

    if (options.dxbc)
    {
        auto render = keyOf(triangle.graph(), ShaderBackend::DirectX);
        names.add(render + ".vs.dxbc");
        names.add(render + ".ps.dxbc");

        for (auto* kernel: kernels)
            names.add(keyOf(*kernel, ShaderBackend::DirectX) + ".cs.dxbc");
    }

    if (options.spirv)
    {
        auto render = keyOf(triangle.graph(), ShaderBackend::Vulkan);

        for (auto target: {"vk11spv13", "vk11spv14", "vk13spv16"})
        {
            names.add(Strings::concat(render, ".", target, ".vert.spv"));
            names.add(Strings::concat(render, ".", target, ".frag.spv"));

            for (auto* kernel: kernels)
                names.add(Strings::concat(keyOf(*kernel, ShaderBackend::Vulkan),
                                          ".",
                                          target,
                                          ".comp.spv"));
        }
    }

    return names;
}

Vector<std::string> expectedBlobNames(const ShaderCompiler::Options& options)
{
    auto kernel = DoublingKernel {};
    return expectedBlobNames(options, {&kernel.graph()});
}

// One declaration per named shader class, once a run wrote any blob at all.
Vector<std::string>
    expectedDeclarationNames(const ShaderCompiler::Report& report,
                             const Vector<const ShaderGraph*>& shaders)
{
    auto names = Vector<std::string> {};

    if (report.blobs.empty())
        return names;

    for (auto* shader: shaders)
    {
        auto name = Precompiled::declarationName(shader->shaderName());

        if (!shader->shaderName().empty() && !names.contains(name))
            names.add(name);
    }

    return names;
}

bool sameNames(const Vector<FilePath>& blobs, const Vector<std::string>& names)
{
    if (blobs.size() != names.size())
        return false;

    for (const auto& blob: blobs)
        if (!names.contains(blob.fileName()))
            return false;

    return true;
}

// The explicit form the overloads taking a Vector<ShaderSet> are tested with.
void visitTestShaders(const ShaderGraphVisitor& visit)
{
    visit(recordTriangle().graph());
    visit(DoublingKernel {}.graph());
}

// Every form of visit() through the macro, which registers the set in this
// test binary: the only EACP_SHADER_SET() GPUCodegenTests has.
EACP_SHADER_SET()
{
    visit(recordTriangle().graph());
    visit<DoublingKernel, NegatingKernel>();
    visit<ScalingKernel>(3.f);
    visit<ScalingKernel>(5.f);
}

auto tTheMacroRegistersItsSet =
    test("ShaderCompiler/aShaderSetMacroRegistersAndCompilesItsShaders") = []
{
    check(ShaderSets::registered().size() == 1);
    check(ShaderCompiler::registeredSets().size() == 1);

    auto visited = Vector<std::string> {};

    ShaderSets::registered()[0]->run(
        [&](const ShaderGraph& graph)
        { visited.add(keyOf(graph, ShaderBackend::Vulkan)); });

    auto doubling = DoublingKernel {};
    auto negating = NegatingKernel {};
    auto byThree = ScalingKernel {3.f};
    auto byFive = ScalingKernel {5.f};

    check(visited.size() == 5);
    check(visited[0] == keyOf(recordTriangle().graph(), ShaderBackend::Vulkan));
    check(visited[1] == keyOf(doubling.graph(), ShaderBackend::Vulkan));
    check(visited[2] == keyOf(negating.graph(), ShaderBackend::Vulkan));
    check(visited[3] == keyOf(byThree.graph(), ShaderBackend::Vulkan));
    check(visited[4] == keyOf(byFive.graph(), ShaderBackend::Vulkan));
    check(visited[3] != visited[4]);

    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);
    auto report = ShaderCompiler::compile(options);

    check(report.succeeded(), report.error);
    check(sameNames(report.blobs,
                    expectedBlobNames(options,
                                      {&doubling.graph(),
                                       &negating.graph(),
                                       &byThree.graph(),
                                       &byFive.graph()})));

    auto triangle = recordTriangle();
    check(sameNames(report.declarations,
                    expectedDeclarationNames(report,
                                             {&triangle.graph(),
                                              &doubling.graph(),
                                              &negating.graph(),
                                              &byThree.graph(),
                                              &byFive.graph()})));
};

// An unsigned division by a constant zero, which compiles everywhere and which
// the Metal compiler warns is undefined.
struct DividingByZeroKernel final : ComputeKernel
{
    DividingByZeroKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, i / 0u);
    }

    Uniform<UIntOutputBuffer> output;

    EACP_SHADER(output)
};

void visitWarnedShader(const ShaderGraphVisitor& visit)
{
    visit(DividingByZeroKernel {}.graph());
}

ShaderCompiler::Options metalOnlyOptionsFor(const TemporaryFile& directory)
{
    auto options = optionsFor(directory);
    options.dxbc = false;
    options.spirv = false;
    return options;
}

auto tWarningsFollowThePolicy =
    test("ShaderCompiler/warningsAreErrorsWhereTheProcessSaysSo") = []
{
    const auto before = getShaderWarningsAsErrors();

    setShaderWarningsAsErrors(false);
    check(!ShaderCompiler::Options {}.warningsAsErrors);

    setShaderWarningsAsErrors(true);
    check(ShaderCompiler::Options {}.warningsAsErrors);

    setShaderWarningsAsErrors(before);
};

auto tAWarningIsKept = test("ShaderCompiler/aShaderThatWarnsIsKeptByDefault") = []
{
    auto directory = TemporaryFile {};
    auto options = metalOnlyOptionsFor(directory);
    options.warningsAsErrors = false;

    if (!options.metal)
        return;

    auto expectedDiagnostics = TestSupport::ExpectedShaderDiagnostics {};
    auto report = ShaderCompiler::compile(options, {&visitWarnedShader});

    check(report.succeeded(), report.error);
    check(!report.compiled.empty());
    check(Files::exists(options.manifest));

    const auto compilations = expectedDiagnostics.getCompilations();
    check(compilations.size() == 1);

    if (compilations.size() == 1)
        check(compilations[0].info.hasWarnings(), compilations[0].info.describe());
};

auto tAWarningFailsTheBuild =
    test("ShaderCompiler/aShaderThatWarnsFailsTheBuildWhenWarningsAreErrors") = []
{
    auto directory = TemporaryFile {};
    auto options = metalOnlyOptionsFor(directory);
    options.warningsAsErrors = true;

    if (!options.metal)
        return;

    auto expectedDiagnostics = TestSupport::ExpectedShaderDiagnostics {};
    auto report = ShaderCompiler::compile(options, {&visitWarnedShader});

    check(!report.succeeded());
    check(contains(report.error, "compiled with warnings"), report.error);
    check(contains(report.error, "DividingByZeroKernel (Metal): warning"),
          report.error);
    check(contains(report.error, "division by zero"), report.error);
    check(!Files::exists(options.manifest));

    const auto compilations = expectedDiagnostics.getCompilations();
    check(compilations.size() == 1);

    if (compilations.size() == 1)
    {
        check(compilations[0].compiler == "Metal");
        check(compilations[0].info.hasWarnings(), compilations[0].info.describe());
        check(compilations[0].shaderName.ends_with("DividingByZeroKernel"),
              compilations[0].shaderName);
    }
};

auto tNoSetsIsAnError = test("ShaderCompiler/failsWithNoShaderSets") = []
{
    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);

    Files::createDirectories(directory.path());
    Files::writeFile(options.manifest, std::string_view {"stale\n"});

    auto report = ShaderCompiler::compile(options, {});

    check(!report.succeeded());
    check(contains(report.error, "EACP_SHADER_SET()"), report.error);
    check(contains(report.error, "SOURCES"), report.error);
    check(!Files::exists(options.manifest));
};

auto tWritesEveryBlobAndTheManifest =
    test("ShaderCompiler/writesEveryBlobItsHostCompilesAndListsThem") = []
{
    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);

    auto report = ShaderCompiler::compile(options, {&visitTestShaders});

    check(report.succeeded(), report.error);
    check(options.spirv == ShaderCompiler::isSpirvAvailable());
    check(options.dxbc == Platform::isWindows());
    check(sameNames(report.blobs, expectedBlobNames(options)));
    check(report.compiled.size() == report.blobs.size());

    if (ShaderCompiler::isSpirvAvailable())
        check(report.blobs.size() >= 9);

    for (const auto& blob: report.blobs)
    {
        check(blob.isAbsolute(), blob.str());
        check(Files::isFile(blob), blob.str());
        check(!Files::readFile(blob).empty(), blob.str());
    }

    auto kernel = DoublingKernel {};
    check(sameNames(report.declarations,
                    expectedDeclarationNames(report, {&kernel.graph()})));

    for (const auto& declaration: report.declarations)
        check(Files::readFile(declaration) == kernel.graph().shaderName(),
              declaration.str());

    auto listed = linesOf(Files::readFile(options.manifest));
    check(listed.size() == report.blobs.size() + report.declarations.size());

    for (const auto& blob: report.blobs)
        check(listed.contains(blob.str()), blob.str());

    for (const auto& declaration: report.declarations)
        check(listed.contains(declaration.str()), declaration.str());
};

auto tTheKeyIsTheHashOfWhatBuildEmits =
    test("ShaderCompiler/namesABlobByTheHashOfTheTextBuildEmits") = []
{
    auto triangle = recordTriangle();
    auto kernel = DoublingKernel {};
    auto native = detail::nativeShaderBackend();

    check(buildShader(triangle.graph(), native).source.source
          == triangle.build().source.source);
    check(buildShader(kernel.graph(), native).source.source
          == kernel.source().source);

    check(ShaderCompiler::keyFor(triangle.build().source.source)
          == keyOf(triangle.graph(), native));
    check(ShaderCompiler::keyFor(emitGlsl(triangle.graph()))
          == keyOf(triangle.graph(), ShaderBackend::Vulkan));
    check(ShaderCompiler::keyFor(emitHlsl(kernel.graph()))
          == keyOf(kernel.graph(), ShaderBackend::DirectX));
    check(ShaderCompiler::keyFor(emitMetal(kernel.graph()))
          == keyOf(kernel.graph(), ShaderBackend::Metal));
    check(ShaderCompiler::keyFor("").size() == 16);
};

auto tASecondRunCompilesNothing =
    test("ShaderCompiler/aSecondRunFindsEveryBlobAndCompilesNone") = []
{
    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);
    auto sets = Vector<ShaderCompiler::ShaderSet> {&visitTestShaders};

    auto first = ShaderCompiler::compile(options, sets);
    auto firstManifest = Files::readFile(options.manifest);
    auto second = ShaderCompiler::compile(options, sets);

    check(first.succeeded(), first.error);
    check(second.succeeded(), second.error);
    check(second.compiled.empty());
    check(second.blobs == first.blobs);
    check(Files::readFile(options.manifest) == firstManifest);
};

auto tAShaderVisitedTwiceIsListedOnce =
    test("ShaderCompiler/listsAShaderTwoSetsShareOnce") = []
{
    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);

    auto report =
        ShaderCompiler::compile(options, {&visitTestShaders, &visitTestShaders});

    check(report.succeeded(), report.error);
    check(sameNames(report.blobs, expectedBlobNames(options)));
};

// A blob no shader names any more - an edited shader's old key - is deleted, so
// the directory mirrors the manifest; anything not named like a blob stays. A
// failed run has no list to mirror and deletes nothing.
auto tSupersededBlobsArePruned =
    test("ShaderCompiler/removesSupersededBlobsOnlyAfterASuccessfulRun") = []
{
    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);
    auto sets = Vector<ShaderCompiler::ShaderSet> {&visitTestShaders};

    auto superseded = Vector<FilePath> {
        options.outputDirectory / "0123456789abcdef.metallib",
        options.outputDirectory / "0123456789abcdef.vs.dxbc",
        options.outputDirectory / "0123456789abcdef.cs.dxil",
        options.outputDirectory / "0123456789abcdef.vk13spv16.frag.spv",
        options.outputDirectory / "0123456789abcdef.shader"};
    auto unrelated =
        Vector<FilePath> {options.outputDirectory / "notes.txt",
                          options.outputDirectory / "FEDCBA9876543210.metallib",
                          options.outputDirectory / "0123456789abcdef.spv.txt"};

    Files::createDirectories(options.outputDirectory);

    for (const auto& file: superseded)
        Files::writeFile(file, std::string_view {"old"});

    for (const auto& file: unrelated)
        Files::writeFile(file, std::string_view {"keep"});

    auto failing = options;
    failing.metal = true;
    failing.metalSdks = {"watchos"};

    check(!ShaderCompiler::compile(failing, sets).succeeded());

    for (const auto& file: superseded)
        check(Files::isFile(file), file.str());

    auto report = ShaderCompiler::compile(options, sets);

    check(report.succeeded(), report.error);
    check(report.removed.size() == superseded.size());

    auto removedNames = Vector<std::string> {};

    for (const auto& file: report.removed)
        removedNames.add(file.fileName());

    for (const auto& file: superseded)
    {
        check(!Files::exists(file), file.str());
        check(removedNames.contains(file.fileName()), file.str());
    }

    for (const auto& file: unrelated)
        check(Files::isFile(file), file.str());

    for (const auto& blob: report.blobs)
        check(Files::isFile(blob), blob.str());

    for (const auto& declaration: report.declarations)
        check(Files::isFile(declaration), declaration.str());

    auto listed = linesOf(Files::readFile(options.manifest));
    check(listed.size() == report.blobs.size() + report.declarations.size());

    auto again = ShaderCompiler::compile(options, sets);
    check(again.succeeded(), again.error);
    check(again.removed.empty());
};

auto tAnUnknownSdkIsRefused = test("ShaderCompiler/refusesAnUnknownMetalSdk") = []
{
    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);
    options.metal = true;
    options.metalSdks = {"watchos"};

    Files::createDirectories(directory.path());
    Files::writeFile(options.manifest, std::string_view {"stale\n"});

    auto report = ShaderCompiler::compile(options, {&visitTestShaders});

    check(!report.succeeded());
    check(contains(report.error, "watchos"), report.error);
    check(report.blobs.empty());
    check(!Files::exists(options.manifest));
};

auto tRunMainReadsTheCommandLine =
    test("ShaderCompiler/runMainTakesTheContractCommandLine") = []
{
    auto directory = TemporaryFile {};
    auto out = (directory.path() / "out").str();
    auto manifest = (directory.path() / "out.manifest").str();

    const char* arguments[] = {"ShaderHost",
                               "--out",
                               out.c_str(),
                               "--manifest",
                               manifest.c_str(),
                               "--no-metal"};

    auto code = ShaderCompiler::runMain(6, arguments, {&visitTestShaders});

    check(code == 0);
    check(Files::isFile(manifest));

    auto lines = linesOf(Files::readFile(manifest));

    for (const auto& line: lines)
        check(!contains(line, ".metallib"), line);

    if (ShaderCompiler::isSpirvAvailable() || Platform::isWindows())
        check(!lines.empty());

    const char* missingOut[] = {"ShaderHost", "--no-metal"};
    check(ShaderCompiler::runMain(2, missingOut, {}) == Args::badArguments);
};

auto tMetalFlagsFollowTheMinimumOs =
    test("ShaderCompiler/picksTheMetalLanguageTheMinimumOsHas") = []
{
    using ShaderCompiler::Detail::findMetalSdk;
    using ShaderCompiler::Detail::metalTargetFor;

    auto mac = *findMetalSdk("macosx");
    auto phone = *findMetalSdk("iphoneos");
    auto simulator = *findMetalSdk("iphonesimulator");

    check(mac.suffix == ".metallib");
    check(phone.suffix == ".ios.metallib");
    check(simulator.suffix == ".iossim.metallib");
    check(!findMetalSdk("watchos"));

    check(metalTargetFor(mac, "11.0", false).languageStandard == "macos-metal2.3");
    check(metalTargetFor(mac, "13.0", false).languageStandard == "metal3.0");
    check(metalTargetFor(phone, "15.0", false).languageStandard == "ios-metal2.4");
    check(metalTargetFor(simulator, "17.2", false).languageStandard == "metal3.1");
    check(metalTargetFor(mac, "15.4", false).languageStandard == "metal3.2");
    check(metalTargetFor(mac, "26.0", false).languageStandard == "metal4.0");
    check(metalTargetFor(phone, "27.0", false).languageStandard == "metal4.1");
    check(metalTargetFor(mac, "28.0", false).languageStandard == "metal4.1");

    check(mac.versionFlag == "-mmacosx-version-min=");
    check(phone.versionFlag == "-mios-version-min=");
    check(simulator.versionFlag == "-mios-simulator-version-min=");

    auto bfloat = metalTargetFor(mac, "11.0", true);
    check(bfloat.languageStandard == "metal3.1");
    check(bfloat.minimumOs == "14.0");
    check(metalTargetFor(mac, "15.0", true).minimumOs == "15.0");

    auto rayQueries = metalTargetFor(mac, "11.0", false, true);
    check(rayQueries.languageStandard == "macos-metal2.4");
    check(rayQueries.minimumOs == "12.0");
    check(metalTargetFor(phone, "15.0", false, true).minimumOs == "15.0");
    check(metalTargetFor(mac, "11.0", true, true).languageStandard == "metal3.1");
    check(metalTargetFor(mac, "11.0", true, true).minimumOs == "14.0");

    check(ShaderCompiler::Detail::isValidOsVersion("10.15"));
    check(!ShaderCompiler::Detail::isValidOsVersion("eleven"));
};

Vector<FilePath> blobsEndingWith(const Vector<FilePath>& blobs,
                                 std::string_view ending)
{
    return EA::Vectors::filter(blobs,
                               [ending](const FilePath& blob)
                               { return blob.fileName().ends_with(ending); });
}

std::optional<Precompiled::D3D12Format> containerFormatOf(const FilePath& blob)
{
    const auto bytes = Files::readFile(blob);

    return Precompiled::containerFormat(
        reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
}

auto tDxilNeedsDxc = test("ShaderCompiler/refusesDxilWithNoCompilerToLoad") = []
{
    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);
    options.dxil = true;

    auto noFolder = ShaderCompiler::compile(options, {&visitTestShaders});
    check(!noFolder.succeeded());
    check(contains(noFolder.error,
                   Platform::isWindows() ? "dxcompiler.dll" : "Windows host"),
          noFolder.error);

    options.dxcDirectory = directory.path();
    Files::createDirectories(directory.path());

    auto emptyFolder = ShaderCompiler::compile(options, {&visitTestShaders});
    check(!emptyFolder.succeeded());
    check(!Files::exists(options.manifest));

    if (Platform::isWindows())
        check(contains(emptyFolder.error, "cannot load DXC from"),
              emptyFolder.error);
};

auto tRecordsItsSettings =
    test("ShaderCompiler/recordsTheCompilerSettingsBesideTheBlobs") = []
{
    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);

    auto report = ShaderCompiler::compile(options, {&visitTestShaders});
    check(report.succeeded(), report.error);

    const auto settings = Files::readFile(
        options.outputDirectory / std::string {ShaderCompiler::settingsFileName});

    check(contains(settings, "dxbc: fxc default") == options.dxbc, settings);
    check(!contains(settings, "dxil"), settings);
};

auto tAnotherFxcLevelRecompiles =
    test("ShaderCompiler/anotherFxcLevelRecompilesTheDxbcAndOnlyThat") = []
{
    if (!Platform::isWindows())
        return;

    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);
    auto sets = Vector<ShaderCompiler::ShaderSet> {&visitTestShaders};

    auto standard = ShaderCompiler::compile(options, sets);
    check(standard.succeeded(), standard.error);

    options.fxcOptimization = Fxc::Optimization::skip;
    auto skipped = ShaderCompiler::compile(options, sets);
    check(skipped.succeeded(), skipped.error);
    check(skipped.compiled == blobsEndingWith(skipped.blobs, ".dxbc"));
    check(skipped.compiled.size() == 3);

    auto again = ShaderCompiler::compile(options, sets);
    check(again.succeeded(), again.error);
    check(again.compiled.empty());
};

auto tCompilesDxilBesideDxbc =
    test("ShaderCompiler/compilesDxilBesideDxbcWithTheRuntimesFlags") = []
{
    auto dxc = testDxcDirectory();

    if (!dxc)
        return;

    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);
    auto sets = Vector<ShaderCompiler::ShaderSet> {&visitTestShaders};
    options.dxil = true;
    options.dxcDirectory = *dxc;

    auto report = ShaderCompiler::compile(options, sets);
    check(report.succeeded(), report.error);

    auto dxil = blobsEndingWith(report.blobs, ".dxil");
    auto dxbc = blobsEndingWith(report.blobs, ".dxbc");
    check(dxil.size() == 3);
    check(dxbc.size() == 3);

    for (const auto& blob: dxil)
        check(containerFormatOf(blob) == Precompiled::D3D12Format::dxil, blob.str());

    for (const auto& blob: dxbc)
        check(containerFormatOf(blob) == Precompiled::D3D12Format::dxbc, blob.str());

    const auto settings = Files::readFile(
        options.outputDirectory / std::string {ShaderCompiler::settingsFileName});
    check(contains(settings, "dxil: dxc 1."), settings);
    check(contains(settings, " -O1\n"), settings);

    options.dxcArguments = {"-O2"};
    auto reflagged = ShaderCompiler::compile(options, sets);
    check(reflagged.succeeded(), reflagged.error);
    check(reflagged.compiled == blobsEndingWith(reflagged.blobs, ".dxil"));

    options.dxil = false;
    auto withoutDxil = ShaderCompiler::compile(options, sets);
    check(withoutDxil.succeeded(), withoutDxil.error);
    check(withoutDxil.compiled.empty());
    check(withoutDxil.removed.size() == 3);
    check(blobsEndingWith(withoutDxil.blobs, ".dxil").empty());
};

// Two overrides, so a set can give one, the other or both.
struct GainKernel final : ComputeKernel
{
    GainKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto gain = overrideConstant<Float>("gain", 2.f);
        auto flip = overrideConstant<Bool>("flip", false);
        auto value = input[i] * gain;
        write(output, i, select(flip, -value, value));
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};

OverrideValues halfGain()
{
    return OverrideValues {}.set("gain", 0.5f);
}

OverrideValues flippedTripleGain()
{
    return OverrideValues {}.set("flip", true).set("gain", 3.f);
}

// Not registered: the macro's set above is the binary's only one.
struct VariantSet final : ShaderSetDefinition
{
    void define() const override
    {
        visit(recordTriangle().graph());
        visitWithOverrides<GainKernel>({halfGain(), flippedTripleGain()});
        visit<DoublingKernel>();
    }
};

ShaderCompiler::ShaderSet setOf(const ShaderSetDefinition& set)
{
    return [&set](const ShaderVariantVisitor& visitor)
    { set.runWithOverrides(visitor); };
}

std::string variantBlobName(const ShaderGraph& graph, const OverrideValues& values)
{
    const auto constants = resolveOverrides(graph, values).specialized;
    return Precompiled::variantKeyFor(keyOf(graph, ShaderBackend::DirectX),
                                      constants)
           + ".cs.dxbc";
}

auto tRunsWithOverrides =
    test("ShaderCompiler/runShowsEachShaderOnceAndRunWithOverridesEachSet") = []
{
    const auto set = VariantSet {};
    auto plain = Vector<std::string> {};

    set.run([&](const ShaderGraph& graph)
            { plain.add(keyOf(graph, ShaderBackend::Vulkan)); });

    auto shown = Vector<std::string> {};
    auto valueCounts = Vector<int> {};

    set.runWithOverrides(
        [&](const ShaderGraph& graph, const OverrideValues& values)
        {
            shown.add(keyOf(graph, ShaderBackend::Vulkan));
            valueCounts.add(values.entries().size());
        });

    const auto gain = keyOf(GainKernel {}.graph(), ShaderBackend::Vulkan);

    check(plain.size() == 3);
    check(plain[1] == gain);
    check(shown.size() == 5);
    check(shown[1] == gain && shown[2] == gain && shown[3] == gain);
    check(valueCounts == Vector<int> {0, 0, 1, 2, 0});
};

auto tPrecompilesVariants =
    test("ShaderCompiler/precompilesEachListedOverrideSetForD3D12Only") = []
{
    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);
    auto gain = GainKernel {};
    auto doubling = DoublingKernel {};
    const auto set = VariantSet {};

    auto report = ShaderCompiler::compile(options, {setOf(set)});
    check(report.succeeded(), report.error);

    auto expected = expectedBlobNames(options, {&gain.graph(), &doubling.graph()});

    if (options.dxbc)
    {
        expected.add(variantBlobName(gain.graph(), halfGain()));
        expected.add(variantBlobName(gain.graph(), flippedTripleGain()));
    }

    check(sameNames(report.blobs, expected));

    if (!options.dxbc)
        return;

    const auto defaults =
        options.outputDirectory
        / (keyOf(gain.graph(), ShaderBackend::DirectX) + ".cs.dxbc");
    const auto variant =
        options.outputDirectory / variantBlobName(gain.graph(), halfGain());

    check(containerFormatOf(variant) == Precompiled::D3D12Format::dxbc);
    check(Files::readFile(variant) != Files::readFile(defaults));
};

auto tDefaultValuesAddNothing =
    test("ShaderCompiler/overrideValuesAtTheirDefaultsAddNoBlob") = []
{
    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);

    auto atDefaults = [](const ShaderVariantVisitor& visit)
    {
        auto kernel = GainKernel {};
        visit(kernel.graph(), {});
        visit(kernel.graph(), OverrideValues {}.set("gain", 2.f));
    };

    auto alone = [](const ShaderVariantVisitor& visit)
    { visit(GainKernel {}.graph(), {}); };

    auto given = ShaderCompiler::compile(options, {atDefaults});
    auto left = ShaderCompiler::compile(options, {alone});

    check(given.succeeded(), given.error);
    check(left.succeeded(), left.error);
    check(given.blobs == left.blobs);
};

auto tRefusedValuesFail =
    test("ShaderCompiler/failsOnOverrideValuesTheShaderRefuses") = []
{
    auto directory = TemporaryFile {};
    auto options = optionsFor(directory);

    auto misspelt = [](const ShaderVariantVisitor& visit)
    {
        auto kernel = GainKernel {};
        visit(kernel.graph(), {});
        visit(kernel.graph(), OverrideValues {}.set("gian", 1.f));
    };

    auto report = ShaderCompiler::compile(options, {misspelt});

    check(!report.succeeded());
    check(contains(report.error, "overrides gian="), report.error);
    check(contains(report.error, "refuses them"), report.error);
    check(!Files::exists(options.manifest));
};

auto tVariantKeys = test("ShaderCompiler/namesAVariantByItsSourceKeyAndDefines") = []
{
    const auto key = keyOf(GainKernel {}.graph(), ShaderBackend::DirectX);

    auto half = PipelineConstants {};
    half.set(PipelineConstant::ofFloat(0, 0.5f));

    auto both = PipelineConstants {};
    both.set(PipelineConstant::ofBool(1, true));
    both.set(PipelineConstant::ofFloat(0, 0.5f));

    auto bothAgain = PipelineConstants {};
    bothAgain.set(PipelineConstant::ofFloat(0, 0.5f));
    bothAgain.set(PipelineConstant::ofBool(1, true));

    check(Precompiled::variantKeyFor(key, {}) == key);
    check(Precompiled::variantKeyFor(key, half) != key);
    check(Precompiled::variantKeyFor(key, half).size() == 16);
    check(Precompiled::variantKeyFor(key, half)
          != Precompiled::variantKeyFor(key, both));
    check(Precompiled::variantKeyFor(key, both)
          == Precompiled::variantKeyFor(key, bothAgain));
    check(Precompiled::variantKeyFor(key, half)
          != Precompiled::variantKeyFor(ShaderCompiler::keyFor("other"), half));
};
} // namespace ShaderCompilerTests
