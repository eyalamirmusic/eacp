#include <eacp/Core/Utils/WinInclude.h>

#include "Backends.h"

#include <eacp/GPU/Shader/FxcFlags-Windows.h>

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cstring>
#include <string>

namespace eacp::GPU::ShaderCompiler::Detail
{
namespace
{
std::string dxbcTextOf(ID3DBlob* blob)
{
    if (blob == nullptr)
        return {};

    auto text = std::string(static_cast<const char*>(blob->GetBufferPointer()),
                            blob->GetBufferSize());

    while (!text.empty() && text.back() == '\0')
        text.pop_back();

    return text;
}
} // namespace

bool isDxbcAvailable()
{
    return true;
}

Blob compileDxbc(const std::string& source,
                 const std::string& entry,
                 const char* profile,
                 Fxc::Optimization optimization,
                 const Vector<ShaderDefine>& defines)
{
    Microsoft::WRL::ComPtr<ID3DBlob> code;
    Microsoft::WRL::ComPtr<ID3DBlob> errors;

    auto macros = Vector<D3D_SHADER_MACRO> {};

    for (const auto& define: defines)
        macros.add({define.name.c_str(), define.value.c_str()});

    macros.add({nullptr, nullptr});

    auto hr = D3DCompile(source.data(),
                         source.size(),
                         nullptr,
                         macros.data(),
                         nullptr,
                         entry.c_str(),
                         profile,
                         Fxc::compileFlags(optimization),
                         0,
                         code.GetAddressOf(),
                         errors.GetAddressOf());

    auto blob = Blob {};
    blob.log = dxbcTextOf(errors.Get());

    if (FAILED(hr) || code == nullptr)
        return blob;

    blob.bytes.resize(code->GetBufferSize());
    std::memcpy(blob.bytes.data(), code->GetBufferPointer(), code->GetBufferSize());
    blob.succeeded = true;
    return blob;
}
} // namespace eacp::GPU::ShaderCompiler::Detail
