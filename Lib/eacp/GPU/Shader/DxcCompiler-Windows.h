#pragma once

#include "CompilationInfo.h"
#include "Dxc.h"
#include "DxcLibrary-Windows.h"
#include "PipelineConstants.h"

#include <eacp/Core/Utils/WinInclude.h>

#include <d3d12.h>

#include <winrt/base.h>

#include <memory>
#include <string>
#include <string_view>

// The half of Dxc.h a ShaderLibrary needs: which compiler a library built on a
// device compiles through, and the compile itself. Not part of GPU.h.
namespace eacp::GPU::Dxc::Detail
{
// D3D12_FEATURE_SHADER_MODEL, asked of the device alone: never loads DXC.
bool supportsShaderModel6(ID3D12Device* device);

// DXR tier 1.1 and Shader Model 6.5, which an inline RayQuery needs, asked of
// the device alone. Device::supportsRayQueries also asks that its driver's
// ray queries be trusted (D3D12Shared::supportsRayQueries).
bool supportsRayQueries(ID3D12Device* device);

// Null means FXC: DXC is disabled, could not be loaded, or the device has no
// Shader Model 6.0. The first call after the options were set loads it.
std::shared_ptr<const Compiler> compilerFor(ID3D12Device* device);

// One stage to signed DXIL in a blob, or null.
// Each define is a -D NAME=VALUE: a pipeline's overrides (PipelineConstants.h).
// What DXC said - its errors, or a successful compile's warnings - is added to
// `messages` as `stage`'s.
winrt::com_ptr<ID3DBlob> compile(const Compiler& compiler,
                                 const std::string& source,
                                 const std::string& entry,
                                 std::string_view profile,
                                 ShaderStage stage,
                                 const Vector<ShaderDefine>& defines,
                                 CompilationInfo& messages);
} // namespace eacp::GPU::Dxc::Detail
