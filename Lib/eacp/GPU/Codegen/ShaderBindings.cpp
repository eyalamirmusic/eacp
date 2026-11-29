#include "ShaderBindings.h"

namespace eacp::GPU
{
int vulkanBufferBinding(int slot)
{
    return RenderPass::bufferBase + slot;
}

int vulkanComputeTextureBinding(int slot)
{
    return ComputePass::textureRegisterBase + slot;
}

int vulkanComputeBufferBinding(int slot)
{
    if (slot < ComputePass::portableBufferSlots)
        return slot;

    return vulkanComputeUniformBinding + 1 + slot - ComputePass::portableBufferSlots;
}
} // namespace eacp::GPU
