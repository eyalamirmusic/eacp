#include "ComputePass.h"

#include "../RayTracing/ComputeAccelerationStructure.h"

namespace eacp::GPU
{
void ComputePass::setInputTexture(const Texture& texture,
                                  int slot,
                                  TextureSampling sampling)
{
    bindNativeInputTexture(TexturePlane::Color, texture, 0, slot, {sampling});
}

void ComputePass::setInputTexture(const Texture& texture,
                                  int slot,
                                  const Sampler& sampler)
{
    bindNativeInputTexture(
        TexturePlane::Color, texture, 0, slot, {.sampler = &sampler});
}

void ComputePass::setInputDepthTexture(const Texture& renderTarget,
                                       int slot,
                                       TextureSampling sampling)
{
    bindNativeInputTexture(TexturePlane::Depth, renderTarget, 0, slot, {sampling});
}

void ComputePass::setInputDepthTexture(const Texture& renderTarget,
                                       int slot,
                                       const Sampler& sampler)
{
    bindNativeInputTexture(
        TexturePlane::Depth, renderTarget, 0, slot, {.sampler = &sampler});
}

void ComputePass::setInputDepthTextureSlice(const Texture& renderTarget,
                                            int slice,
                                            int slot,
                                            TextureSampling sampling)
{
    bindNativeInputTexture(
        TexturePlane::DepthSlice, renderTarget, slice, slot, {sampling});
}

void ComputePass::setInputDepthTextureSlice(const Texture& renderTarget,
                                            int slice,
                                            int slot,
                                            const Sampler& sampler)
{
    bindNativeInputTexture(
        TexturePlane::DepthSlice, renderTarget, slice, slot, {.sampler = &sampler});
}

void ComputePass::setAccelerationStructure(
    const TopLevelAccelerationStructure& structure, int slot)
{
    if (const auto* fallback = structure.computeFallback())
    {
        if (structure.isBuilt() && fallback->records() != nullptr)
            setInputBuffer(*fallback->records(), slot);

        return;
    }

    setNativeAccelerationStructure(structure, slot);
}

const ComputePass::Recorded& ComputePass::recorded() const
{
    return counts;
}

ThreadGroupShape ComputePass::groupFor1D() const
{
    return boundGroup.isSet() ? boundGroup
                              : ThreadGroupShape {threadGroupWidth, 1, 1};
}

ThreadGroupShape ComputePass::groupFor2D() const
{
    return boundGroup.isSet()
               ? boundGroup
               : ThreadGroupShape {threadGroupSize2D, threadGroupSize2D, 1};
}

ThreadGroupShape ComputePass::groupFor3D() const
{
    return boundGroup.isSet() ? boundGroup
                              : ThreadGroupShape {threadGroupSize3D,
                                                  threadGroupSize3D,
                                                  threadGroupSize3D};
}

void ComputePass::setPipeline(const ComputePipeline& pipeline)
{
    ++counts.pipelineSets;
    encodePipeline(pipeline);
}

void ComputePass::dispatch(int count)
{
    ++counts.dispatches;
    encodeDispatch(count);
}

void ComputePass::dispatch(int width, int height)
{
    ++counts.dispatches;
    encodeDispatch(width, height);
}

void ComputePass::dispatch(int width, int height, int depth)
{
    ++counts.dispatches;
    encodeDispatch(width, height, depth);
}

void ComputePass::dispatchIndirect(const Buffer& arguments,
                                   std::int64_t offsetInBytes)
{
    ++counts.indirectDispatches;
    encodeDispatchIndirect(arguments, offsetInBytes);
}

void ComputePass::barrier()
{
    ++counts.barriers;
    encodeBarrier();
}
} // namespace eacp::GPU
