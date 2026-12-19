#include "Backends.h"

namespace eacp::GPU::ShaderCompiler::Detail
{
bool isDxbcAvailable()
{
    return false;
}

Blob compileDxbc(const std::string&,
                 const std::string&,
                 const char*,
                 Fxc::Optimization,
                 const Vector<ShaderDefine>&)
{
    return Blob {false, {}, "DXBC can only be compiled on a Windows host"};
}
} // namespace eacp::GPU::ShaderCompiler::Detail
