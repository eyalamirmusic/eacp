#pragma once

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/FilePath.h>
#include <eacp/GPU/Codegen/Forward.h>
#include <eacp/GPU/Shader/Dxc.h>
#include <eacp/GPU/Shader/Fxc.h>
#include <eacp/GPU/Shader/ShaderCompilation.h>

#include <concepts>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

// The build-time half of ahead-of-time shader compilation. A shader host
// executable, generated from CMake/ShaderHostMain.cpp.in, links an app's shader
// translation units, whose EACP_SHADER_SET()s (Codegen/ShaderSets.h) register
// themselves, and calls runMain, which emits each registered
// graph's source for every dialect it compiles, names it by the hash of that
// text and writes one blob per target into the output directory, for ResEmbed
// to embed under the EacpShaders category. A blob already there is current,
// since its name is the hash of the source it was compiled from, unless the
// compiler settings recorded beside it (FXC's level, DXC's version and flags)
// differ from this run's, which recompiles that format.
//
// The names, spelled by Shader/PrecompiledNames.h for both halves, `<key>` being
// Precompiled::keyFor of the text ShaderBuilder::build() hands the runtime for
// that dialect:
//   Metal   <key>.metallib, <key>.ios.metallib, <key>.iossim.metallib
//   D3D12   <key>.vs.dxbc and <key>.ps.dxbc, or <key>.cs.dxbc, and the same
//           with .dxil; and for each set of override values a shader set
//           lists, the same under Precompiled::variantKeyFor(<key>, set)
//   Vulkan  <key>.<target>.vert.spv and .frag.spv, or .comp.spv, for each of
//           vk11spv13, vk11spv14 and vk13spv16
// and <keyFor(class name)>.shader for each named shader class with a blob.
namespace eacp::GPU::ShaderCompiler
{
// One set of shaders: shows the visitor every graph in it, with each set of
// override values it is drawn with (ShaderSetDefinition::runWithOverrides).
// Built from either kind of function, so one that knows nothing of overrides
// - void(const ShaderGraphVisitor&) - shows each graph at its defaults. The
// overloads that take none use every EACP_SHADER_SET() registered in the
// process.
class ShaderSet
{
public:
    using GraphSource = std::function<void(const ShaderGraphVisitor&)>;
    using VariantSource = std::function<void(const ShaderVariantVisitor&)>;

    template <typename Function>
        requires std::invocable<const Function&, const ShaderVariantVisitor&>
    ShaderSet(Function function)
        : variants(std::move(function))
    {
    }

    template <typename Function>
        requires std::invocable<const Function&, const ShaderGraphVisitor&>
                 && (!std::invocable<const Function&, const ShaderVariantVisitor&>)
    ShaderSet(Function function)
        : variants(withDefaultsOnly(std::move(function)))
    {
    }

    void operator()(const ShaderVariantVisitor& visitor) const;

private:
    static VariantSource withDefaultsOnly(GraphSource graphs);

    VariantSource variants;
};

// ShaderSets::registered(), each as a ShaderSet.
Vector<ShaderSet> registeredSets();

// Whether this build of the tool carries the GLSL-to-SPIR-V compiler, which it
// does wherever eacp-spirv is built (EACP_BUILD_SPIRV).
bool isSpirvAvailable();

// Whether `xcrun -sdk <sdk> metal` can run: an installed Xcode answers
// `xcrun --find metal` even when its Metal Toolchain component is missing, so
// this asks the compiler itself for its version.
bool isMetalToolchainAvailable(std::string_view sdk);

// The command line, field for field. The defaults are the host's: Metal for
// macOS on a Mac, DXBC on Windows, SPIR-V wherever eacp-spirv was built.
struct Options
{
    FilePath outputDirectory;

    // Receives every blob path this run produced or found present, absolute,
    // one per line. Empty writes no manifest.
    FilePath manifest;

    // macosx, iphoneos or iphonesimulator, each its own metallib.
    Vector<std::string> metalSdks {"macosx"};

    // The oldest OS each metallib must load on, which also picks the Metal
    // language version: a plain version ("12.0") for every SDK, or
    // "<sdk>=<version>" for one. Unnamed SDKs take the deployment floor in
    // CMake/AppleSetup.cmake: macOS 11.0, iOS 15.0.
    Vector<std::string> metalMinimumOs;

    // The level FXC compiles DXBC at. Its own setting, not the runtime's
    // Fxc::getOptimization, so an app may compile at run time unoptimized and
    // still ship optimized blobs.
    Fxc::Optimization fxcOptimization = Fxc::Optimization::standard;

    // DXIL for Shader Model 6.0 devices, beside the DXBC every device loads,
    // compiled by the dxcompiler.dll in dxcDirectory with the runtime DXC's
    // profiles and flags. A Windows host only.
    bool dxil = false;
    FilePath dxcDirectory;
    Vector<std::string> dxcArguments = Dxc::Options {}.arguments;

    bool metal = Platform::isMac();
    bool dxbc = Platform::isWindows();
    bool spirv = isSpirvAvailable();
    bool verbose = false;

    // Whether a blob that compiled with a warning fails the run. Starts as
    // getShaderWarningsAsErrors(), so EACP_SHADER_WARNINGS_AS_ERRORS in the
    // build's environment turns it on.
    bool warningsAsErrors = getShaderWarningsAsErrors();
};

// What compile() did. A success deletes every blob-named file in the output
// directory that `blobs` and `declarations` do not list, so the directory
// mirrors the manifest.
// A compile with an error is a failure, and so is one with a warning under
// Options::warningsAsErrors: it leaves `error` naming the shader, the target
// and the compiler's log, removes the manifest and deletes nothing. Every
// compile also goes to the shader compilation handler
// (Shader/ShaderCompilation.h).
struct Report
{
    bool succeeded() const;

    Vector<FilePath> blobs;

    // One <key>.shader per named shader class that produced a blob
    // (Precompiled::declarationName), listed in the manifest after the blobs.
    Vector<FilePath> declarations;
    Vector<FilePath> compiled;
    Vector<FilePath> removed;
    std::string error;
};

// The blob name's stem for one dialect's source text.
std::string keyFor(std::string_view source);

// Beside the blobs: one "<format>: <settings>" line for each format whose
// compiler has settings, rewritten by every run that succeeds.
inline constexpr std::string_view settingsFileName = "compiler-settings.txt";

// No sets at all is a failure: a forgotten EACP_SHADER_SET(), or its
// translation unit missing from eacp_add_precompiled_shaders' SOURCES.
Report compile(const Options& options, const Vector<ShaderSet>& sets);
Report compile(const Options& options);

// compile(), printing what it did with --verbose and the error otherwise.
// Returns the process exit code.
int run(const Options& options, const Vector<ShaderSet>& sets);
int run(const Options& options);

// Parses the command line into Options and runs, with a shader compilation
// handler that prints only the warnings of a blob that is kept, since run()
// prints each failure itself:
//   --out <dir> --manifest <file> [--metal-sdk macosx|iphoneos|iphonesimulator]...
//   [--metal-min-os <version>|<sdk>=<version>]... [--no-metal] [--no-dxbc]
//   [--fxc-optimization default|skip|0|1|2|3] [--dxc <dir>] [--no-spirv]
//   [--warnings-as-errors] [--verbose]
int runMain(int argc, const char* const* argv, const Vector<ShaderSet>& sets);
int runMain(int argc, const char* const* argv);
} // namespace eacp::GPU::ShaderCompiler
