#pragma once

#include "ShaderSource.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

// D3D12's two precompiled formats and which one a device loads. DXBC is FXC's
// Shader Model 5.0 bytecode, which every D3D12 device runs; DXIL is DXC's
// Shader Model 6.0, which only a device reporting 6.0 does. Both are in the
// same "DXBC" container, so only its parts tell them apart. Device-free, so the
// build and the tests read it anywhere.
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

// DXIL for a container with a DXIL part, DXBC for one with SHEX or SHDR.
// Nullopt for anything else: no "DXBC" magic, a total size other than `size`,
// a part table running past the end, or neither kind of code.
std::optional<D3D12Format> containerFormat(const std::uint8_t* data,
                                           std::size_t size);

// Given which formats have every stage embedded: on a Shader Model 6.0 device
// the preferred format, else the other; on any other device DXBC whatever the
// preference. Nullopt means compiling the source.
std::optional<D3D12Format> chooseFormat(bool supportsShaderModel6,
                                        bool hasDxil,
                                        bool hasDxbc,
                                        D3D12Format preferred = D3D12Format::dxil);

inline constexpr auto formatEnvironmentVariable =
    std::string_view {"EACP_D3D12_SHADER_FORMAT"};

// Which format a Shader Model 6.0 device loads when both are embedded: DXIL by
// default. Process-wide and portable like Fxc::setOptimization, taking effect
// for the next ShaderLibrary built. EACP_D3D12_SHADER_FORMAT, "dxil" or
// "dxbc", overrides it; any other value is logged once and ignored.
void setPreferredFormat(D3D12Format format);
D3D12Format getPreferredFormat();

// "dxil" and "dxbc".
std::optional<D3D12Format> parseFormat(std::string_view name);
} // namespace eacp::GPU::Precompiled
