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

namespace eacp::GPU::Dxc::Detail
{
inline constexpr std::string_view vertexProfile = "vs_6_0";
inline constexpr std::string_view pixelProfile = "ps_6_0";
inline constexpr std::string_view computeProfile = "cs_6_0";

inline constexpr std::string_view rayQueryVertexProfile = "vs_6_5";
inline constexpr std::string_view rayQueryPixelProfile = "ps_6_5";
inline constexpr std::string_view rayQueryComputeProfile = "cs_6_5";

inline bool declaresRayQuery(std::string_view hlsl)
{
    return hlsl.find("RayQuery<") != std::string_view::npos;
}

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
    Compiler(const FilePath& directory, Vector<std::string> arguments);

    Compiler(const Compiler&) = delete;
    Compiler& operator=(const Compiler&) = delete;

    bool isValid() const;
    const std::string& error() const;

    // "major.minor.commits (hash)".
    std::string version() const;

    // Signed DXIL, or null; DXC's output is added to `messages` either way.
    winrt::com_ptr<IDxcBlob> compile(const std::string& source,
                                     const std::string& entry,
                                     std::string_view profile,
                                     ShaderStage stage,
                                     const Vector<ShaderDefine>& defines,
                                     CompilationInfo& messages) const;

private:
    Plugins::DynamicLibrary validator;
    Plugins::DynamicLibrary library;

    // Released before either library unmaps.
    winrt::com_ptr<IDxcCompiler3> compiler;
    Vector<std::string> extraArguments;
    std::string loadError;

    mutable Threads::Mutex compiling;
};
} // namespace eacp::GPU::Dxc::Detail
