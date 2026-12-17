#pragma once

#include "../Spirv/SpirvCompiler.h"
#include "PipelineConstants.h"

#include <string>
#include <string_view>

// How a precompiled shader blob is named: <keyFor(source)><suffix>, under
// resourceCategory. In eacp-gpu-codegen and free of ResEmbed, so the build-time
// compiler (eacp-shader-compiler, linking only eacp-gpu-codegen) names what it
// writes through the very functions the runtime (PrecompiledShaders.h) looks it
// up by.
namespace eacp::GPU
{
struct ShaderSource;
}

namespace eacp::GPU::Precompiled
{
inline constexpr std::string_view resourceCategory = "EacpShaders";

inline constexpr std::string_view macMetalSuffix = ".metallib";
inline constexpr std::string_view iosMetalSuffix = ".ios.metallib";
inline constexpr std::string_view iosSimulatorMetalSuffix = ".iossim.metallib";

inline constexpr std::string_view vertexDxbcSuffix = ".vs.dxbc";
inline constexpr std::string_view pixelDxbcSuffix = ".ps.dxbc";
inline constexpr std::string_view computeDxbcSuffix = ".cs.dxbc";

inline constexpr std::string_view vertexDxilSuffix = ".vs.dxil";
inline constexpr std::string_view pixelDxilSuffix = ".ps.dxil";
inline constexpr std::string_view computeDxilSuffix = ".cs.dxil";

// The emitted text is the whole identity: two sources that hash alike share a
// binary, and any change to the emitter changes every key it touches.
std::string keyFor(std::string_view sourceText);
std::string keyFor(const ShaderSource& source);

// The key of the blobs D3D12 loads for one set of pipeline constants: the
// source's key itself for the empty set, else the hash of that key and the
// EACP_OVERRIDE_<id> defines (hlslDefinesFor) the set is compiled with. Metal
// and Vulkan specialise one blob, so only D3D12 names variants.
std::string variantKeyFor(std::string_view sourceKey,
                          const PipelineConstants& constants);

std::string resourceName(std::string_view key, std::string_view suffix);

// Beside the blobs, one resource per shader class a set visited, holding its
// name: <keyFor(name)>.shader. It tells a miss of a shader the build meant to
// precompile - a stale blob, a variant no set visited - from one of a shader
// it never saw, which compiles at run time unremarked.
inline constexpr std::string_view declarationSuffix = ".shader";

std::string declarationName(std::string_view shaderName);

std::string_view spirvStageSuffix(Spirv::Stage stage);

// <key>.<target>.<stage>.spv, e.g. "0123456789abcdef.vk13spv16.frag.spv".
std::string spirvResourceName(std::string_view key,
                              Spirv::Target target,
                              Spirv::Stage stage);
} // namespace eacp::GPU::Precompiled
