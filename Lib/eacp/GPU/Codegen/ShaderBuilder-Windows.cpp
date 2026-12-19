#include "ShaderBuilder.h"

namespace eacp::GPU::detail
{
ShaderBackend nativeShaderBackend()
{
    return ShaderBackend::DirectX;
}
} // namespace eacp::GPU::detail
