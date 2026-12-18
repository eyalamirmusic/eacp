#pragma once

#include "CompilationInfo.h"
#include "PipelineConstants.h"

#include <eacp/Core/Plugins/DynamicLibrary.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/FilePath.h>
#include <eacp/Core/Utils/WinInclude.h>

#include <dxcapi.h>

#include <winrt/base.h>

#include <string>
#include <string_view>

// One dxcompiler.dll loaded by path, and the one compile the runtime
// (Dxc-Windows.cpp) and the build (eacp-shader-compiler's DXIL) both make with
// it, so a precompiled DXIL blob is the bytes the runtime would have compiled
// from the same text. In eacp-gpu-codegen so the build tool has it without a
// device. Nothing links dxcompiler.lib.
namespace eacp::GPU::Dxc::Detail
{
inline constexpr std::string_view vertexProfile = "vs_6_0";
inline constexpr std::string_view pixelProfile = "ps_6_0";
inline constexpr std::string_view computeProfile = "cs_6_0";

// What a source that traces rays compiles at instead: inline RayQuery is
// Shader Model 6.5, and FXC has no Shader Model 6 at all.
inline constexpr std::string_view rayQueryVertexProfile = "vs_6_5";
inline constexpr std::string_view rayQueryPixelProfile = "ps_6_5";
inline constexpr std::string_view rayQueryComputeProfile = "cs_6_5";

// Whether HLSL declares a ray query, for the paths that have the text and not
// ShaderSource::usesRayQueries: the build's precompiler and a hand-written
// source that left the flag unset.
inline bool declaresRayQuery(std::string_view hlsl)
{
    return hlsl.find("RayQuery<") != std::string_view::npos;
}

// The profile `stage` compiles at, Shader Model 6.5 for a ray query.
inline std::string_view profileFor(ShaderStage stage, bool rayQueries)
{
    switch (stage)
    {
        case ShaderStage::Vertex:
            return rayQueries ? rayQueryVertexProfile : vertexProfile;
        case ShaderStage::Fragment:
            return rayQueries ? rayQueryPixelProfile : pixelProfile;
        case ShaderStage::Compute:
            break;
    }

    return rayQueries ? rayQueryComputeProfile : computeProfile;
}

class Compiler
{
public:
    // Older releases sign their output by loading dxil.dll by name, and a
    // name-only LoadLibrary finds a module already in the process before it
    // searches any directory, so mapping it first by its full path is what
    // lets a compiler outside the exe's folder find it. v1.9 signs without it.
    Compiler(const FilePath& directory, Vector<std::string> arguments);

    Compiler(const Compiler&) = delete;
    Compiler& operator=(const Compiler&) = delete;

    bool isValid() const;
    const std::string& error() const;

    // IDxcVersionInfo's "major.minor.commits (hash)".
    std::string version() const;

    // -E <entry> -T <profile> -Ges, the arguments, then -D NAME=VALUE for each
    // define. Signed DXIL, or null; what DXC said is added to `messages` as
    // `stage`'s either way.
    winrt::com_ptr<IDxcBlob> compile(const std::string& source,
                                     const std::string& entry,
                                     std::string_view profile,
                                     ShaderStage stage,
                                     const Vector<ShaderDefine>& defines,
                                     CompilationInfo& messages) const;

private:
    Plugins::DynamicLibrary validator;
    Plugins::DynamicLibrary library;

    // After the libraries, so it is released before either unmaps.
    winrt::com_ptr<IDxcCompiler3> compiler;
    Vector<std::string> extraArguments;
    std::string loadError;

    // One IDxcCompiler3 is not free-threaded, and libraries are built on
    // several threads for several devices.
    mutable Threads::Mutex compiling;
};
} // namespace eacp::GPU::Dxc::Detail
