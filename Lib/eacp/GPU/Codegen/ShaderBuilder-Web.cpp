#include "ShaderBuilder.h"

namespace eacp::GPU::detail
{
ShaderBackend nativeShaderBackend()
{
    return ShaderBackend::WebGPU;
}
} // namespace eacp::GPU::detail
