#pragma once

#include "../Spirv/SpirvCompiler.h"
#include "PipelineConstants.h"

#include <string>
#include <string_view>

// A blob is named <keyFor(source)><suffix>, under resourceCategory.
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

std::string keyFor(std::string_view sourceText);
std::string keyFor(const ShaderSource& source);

// D3D12 only; `sourceKey` itself for the empty set.
std::string variantKeyFor(std::string_view sourceKey,
                          const PipelineConstants& constants);

std::string resourceName(std::string_view key, std::string_view suffix);

inline constexpr std::string_view declarationSuffix = ".shader";

std::string declarationName(std::string_view shaderName);

std::string_view spirvStageSuffix(Spirv::Stage stage);

// <key>.<target>.<stage>.spv, e.g. "0123456789abcdef.vk13spv16.frag.spv".
std::string spirvResourceName(std::string_view key,
                              Spirv::Target target,
                              Spirv::Stage stage);
} // namespace eacp::GPU::Precompiled
