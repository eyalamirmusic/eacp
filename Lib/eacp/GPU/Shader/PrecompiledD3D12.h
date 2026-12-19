#pragma once

#include "ShaderSource.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace eacp::GPU::Precompiled
{
enum class D3D12Format
{
    dxbc,
    dxil
};

std::string_view formatName(D3D12Format format);

// .vs.dxbc, .ps.dxbc and .cs.dxbc, or .vs.dxil, .ps.dxil and .cs.dxil.
std::string_view d3d12Suffix(D3D12Format format, ShaderStage stage);

// Nullopt for anything that is not a well-formed DXBC or DXIL container.
std::optional<D3D12Format> containerFormat(const std::uint8_t* data,
                                           std::size_t size);

// Nullopt means compiling the source.
std::optional<D3D12Format> chooseFormat(bool supportsShaderModel6,
                                        bool hasDxil,
                                        bool hasDxbc,
                                        D3D12Format preferred = D3D12Format::dxil);

inline constexpr auto formatEnvironmentVariable =
    std::string_view {"EACP_D3D12_SHADER_FORMAT"};

// For a Shader Model 6.0 device with both embedded. Takes effect for the next
// ShaderLibrary built; formatEnvironmentVariable overrides it.
void setPreferredFormat(D3D12Format format);
D3D12Format getPreferredFormat();

// "dxil" and "dxbc".
std::optional<D3D12Format> parseFormat(std::string_view name);
} // namespace eacp::GPU::Precompiled
