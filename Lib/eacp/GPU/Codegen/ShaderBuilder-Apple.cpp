#include "ShaderBuilder.h"

namespace eacp::GPU::detail
{
ShaderBackend nativeShaderBackend()
{
    return ShaderBackend::Metal;
}
} // namespace eacp::GPU::detail
