#pragma once

#include "../Frame/ComputePass.h"
#include "../Frame/RenderPass.h"

namespace eacp::GPU
{
constexpr int maxTextureSlots = RenderPass::maxStageTextureSlots;

constexpr int maxComputeTextureSlots = 8;

// Bound as a UNIFORM_BUFFER_DYNAMIC, its offset supplied per draw.
constexpr int vulkanUniformBinding = 0;

constexpr int vulkanTextureBindingBase = 8;

constexpr int vulkanTextureBinding(int slot)
{
    return vulkanTextureBindingBase + slot;
}

int vulkanBufferBinding(int slot);

static_assert(vulkanTextureBinding(RenderPass::maxStageTextureSlots - 1)
                  < RenderPass::bufferBase,
              "every texture binding must stay below the storage buffers");

int vulkanComputeTextureBinding(int slot);

constexpr int vulkanComputeUniformBinding = ComputePass::uniformBase;

int vulkanComputeBufferBinding(int slot);

// All in @group(0), shared by render programs and kernels.
constexpr int webgpuUniformBinding = 0;
constexpr int webgpuBufferBindingBase = 1;
constexpr int webgpuTextureBindingBase =
    webgpuBufferBindingBase + ComputePass::maxBufferSlots;
constexpr int webgpuSamplerBindingBase =
    webgpuTextureBindingBase + RenderPass::maxStageTextureSlots;

constexpr int webgpuBufferBinding(int slot)
{
    return webgpuBufferBindingBase + slot;
}

constexpr int webgpuTextureBinding(int slot)
{
    return webgpuTextureBindingBase + slot;
}

constexpr int webgpuSamplerBinding(int slot)
{
    return webgpuSamplerBindingBase + slot;
}

static_assert(webgpuTextureBinding(0) == 17 && webgpuSamplerBinding(0) == 33,
              "the WebGPU backend builds its layouts from these numbers");
} // namespace eacp::GPU
