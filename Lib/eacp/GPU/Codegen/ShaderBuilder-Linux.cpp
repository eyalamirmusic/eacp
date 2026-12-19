#include "ShaderBuilder.h"

namespace eacp::GPU::detail
{
ShaderBackend nativeShaderBackend()
{
    return ShaderBackend::Vulkan;
}
} // namespace eacp::GPU::detail
