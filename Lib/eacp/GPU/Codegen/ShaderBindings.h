#pragma once

#include "../Frame/ComputePass.h"
#include "../Frame/RenderPass.h"

namespace eacp::GPU
{
// The texture slots a render stage has on every backend, the codegen layer's
// included: t0..t15 on D3D12, under the storage buffers at
// RenderPass::bufferRegisterBase.
constexpr int maxTextureSlots = RenderPass::maxStageTextureSlots;

// A kernel's texture slots, on every backend. The D3D12 compute root signature
// spends a table per slot on reads, another on writes and a third on the
// per-bind sampler, and Vulkan's compute uniform block sits at the binding
// above the last, so compute stays at eight.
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

// The portable slots hold the low bindings, under the textures; the slots only
// Metal and Vulkan have sit above the uniform block, so that adding them moved
// no binding an existing shader names.
int vulkanComputeBufferBinding(int slot);

// WGSL's bindings, every one in @group(0) and the same for a render program
// and a kernel: the uniform block, then a run of sixteen for each of the
// storage buffers, the textures and the samplers, by slot. A sampled texture's
// own sampler is at its slot's sampler binding, as a sampler slot's is.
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
