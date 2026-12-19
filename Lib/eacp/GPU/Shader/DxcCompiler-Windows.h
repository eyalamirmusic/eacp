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

namespace eacp::GPU::Dxc::Detail
{
// Never loads DXC.
bool supportsShaderModel6(ID3D12Device* device);

// Asks the device alone; Device::supportsRayQueries also checks the driver.
bool supportsRayQueries(ID3D12Device* device);

// Null means FXC. The first call after the options were set loads DXC.
std::shared_ptr<const Compiler> compilerFor(ID3D12Device* device);

// Signed DXIL, or null; DXC's output is added to `messages` either way.
winrt::com_ptr<ID3DBlob> compile(const Compiler& compiler,
                                 const std::string& source,
                                 const std::string& entry,
                                 std::string_view profile,
                                 ShaderStage stage,
                                 const Vector<ShaderDefine>& defines,
                                 CompilationInfo& messages);
} // namespace eacp::GPU::Dxc::Detail
