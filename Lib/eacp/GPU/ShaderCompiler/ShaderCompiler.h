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

// Blob names and the command line: "Compiling shaders at build time" in
// GPU/README.md.
namespace eacp::GPU::ShaderCompiler
{
// A function taking a ShaderGraphVisitor shows each graph at its defaults.
// The overloads that take no sets use every registered EACP_SHADER_SET().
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

Vector<ShaderSet> registeredSets();

bool isSpirvAvailable();

// Asks the compiler for its version, so a missing Metal Toolchain answers false.
bool isMetalToolchainAvailable(std::string_view sdk);

// The command line, field for field.
struct Options
{
    FilePath outputDirectory;

    // Empty writes no manifest.
    FilePath manifest;

    // macosx, iphoneos or iphonesimulator.
    Vector<std::string> metalSdks {"macosx"};

    // "12.0" for every SDK, or "<sdk>=<version>" for one.
    Vector<std::string> metalMinimumOs;

    // Independent of the runtime's Fxc::getOptimization.
    Fxc::Optimization fxcOptimization = Fxc::Optimization::standard;

    // Windows hosts only.
    bool dxil = false;
    FilePath dxcDirectory;
    Vector<std::string> dxcArguments = Dxc::Options {}.arguments;

    bool metal = Platform::isMac();
    bool dxbc = Platform::isWindows();
    bool spirv = isSpirvAvailable();
    bool verbose = false;
    bool warningsAsErrors = getShaderWarningsAsErrors();
};

// A failure leaves `error` set, removes the manifest and deletes nothing; a
// success deletes every blob-named file in the output directory it does not list.
struct Report
{
    bool succeeded() const;

    Vector<FilePath> blobs;
    Vector<FilePath> declarations;
    Vector<FilePath> compiled;
    Vector<FilePath> removed;
    std::string error;
};

std::string keyFor(std::string_view source);

inline constexpr std::string_view settingsFileName = "compiler-settings.txt";

// No sets at all is a failure.
Report compile(const Options& options, const Vector<ShaderSet>& sets);
Report compile(const Options& options);

// Returns the process exit code.
int run(const Options& options, const Vector<ShaderSet>& sets);
int run(const Options& options);

int runMain(int argc, const char* const* argv, const Vector<ShaderSet>& sets);
int runMain(int argc, const char* const* argv);
} // namespace eacp::GPU::ShaderCompiler
