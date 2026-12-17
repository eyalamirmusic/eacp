#include "Backends.h"

// DXC is loaded only on Windows.

namespace eacp::GPU::ShaderCompiler::Detail
{
struct DxilCompiler::Native
{
};

DxilCompiler::DxilCompiler(const FilePath&, Vector<std::string>) {}

DxilCompiler::~DxilCompiler() = default;

bool DxilCompiler::isValid() const
{
    return false;
}

std::string DxilCompiler::error() const
{
    return "DXIL can only be compiled on a Windows host";
}

std::string DxilCompiler::version() const
{
    return {};
}

Blob DxilCompiler::compile(const std::string&,
                           const std::string&,
                           ShaderStage,
                           const Vector<ShaderDefine>&) const
{
    return Blob {false, {}, error()};
}
} // namespace eacp::GPU::ShaderCompiler::Detail
