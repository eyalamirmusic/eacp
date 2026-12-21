#include "RenderPass.h"

#include "../RayTracing/ComputeAccelerationStructure.h"

#include <eacp/Core/Utils/Logging.h>

namespace eacp::GPU
{
void RenderPass::setFragmentTexture(const Texture& texture,
                                    int slot,
                                    TextureSampling sampling)
{
    bindNativeTexture(
        ShaderStage::Fragment, TexturePlane::Color, texture, 0, slot, {sampling});
}

void RenderPass::setFragmentTexture(const Texture& texture,
                                    int slot,
                                    const Sampler& sampler)
{
    bindNativeTexture(ShaderStage::Fragment,
                      TexturePlane::Color,
                      texture,
                      0,
                      slot,
                      {.sampler = &sampler});
}

void RenderPass::setFragmentDepthTexture(const Texture& renderTarget,
                                         int slot,
                                         TextureSampling sampling)
{
    bindNativeTexture(ShaderStage::Fragment,
                      TexturePlane::Depth,
                      renderTarget,
                      0,
                      slot,
                      {sampling});
}

void RenderPass::setFragmentDepthTexture(const Texture& renderTarget,
                                         int slot,
                                         const Sampler& sampler)
{
    bindNativeTexture(ShaderStage::Fragment,
                      TexturePlane::Depth,
                      renderTarget,
                      0,
                      slot,
                      {.sampler = &sampler});
}

void RenderPass::setFragmentDepthTextureSlice(const Texture& renderTarget,
                                              int slice,
                                              int slot,
                                              TextureSampling sampling)
{
    bindNativeTexture(ShaderStage::Fragment,
                      TexturePlane::DepthSlice,
                      renderTarget,
                      slice,
                      slot,
                      {sampling});
}

void RenderPass::setFragmentDepthTextureSlice(const Texture& renderTarget,
                                              int slice,
                                              int slot,
                                              const Sampler& sampler)
{
    bindNativeTexture(ShaderStage::Fragment,
                      TexturePlane::DepthSlice,
                      renderTarget,
                      slice,
                      slot,
                      {.sampler = &sampler});
}

void RenderPass::setVertexTexture(const Texture& texture,
                                  int slot,
                                  TextureSampling sampling)
{
    bindNativeTexture(
        ShaderStage::Vertex, TexturePlane::Color, texture, 0, slot, {sampling});
}

void RenderPass::setVertexTexture(const Texture& texture,
                                  int slot,
                                  const Sampler& sampler)
{
    bindNativeTexture(ShaderStage::Vertex,
                      TexturePlane::Color,
                      texture,
                      0,
                      slot,
                      {.sampler = &sampler});
}

void RenderPass::setVertexDepthTexture(const Texture& renderTarget,
                                       int slot,
                                       TextureSampling sampling)
{
    bindNativeTexture(
        ShaderStage::Vertex, TexturePlane::Depth, renderTarget, 0, slot, {sampling});
}

void RenderPass::setVertexDepthTexture(const Texture& renderTarget,
                                       int slot,
                                       const Sampler& sampler)
{
    bindNativeTexture(ShaderStage::Vertex,
                      TexturePlane::Depth,
                      renderTarget,
                      0,
                      slot,
                      {.sampler = &sampler});
}

void RenderPass::setVertexDepthTextureSlice(const Texture& renderTarget,
                                            int slice,
                                            int slot,
                                            TextureSampling sampling)
{
    bindNativeTexture(ShaderStage::Vertex,
                      TexturePlane::DepthSlice,
                      renderTarget,
                      slice,
                      slot,
                      {sampling});
}

void RenderPass::setVertexDepthTextureSlice(const Texture& renderTarget,
                                            int slice,
                                            int slot,
                                            const Sampler& sampler)
{
    bindNativeTexture(ShaderStage::Vertex,
                      TexturePlane::DepthSlice,
                      renderTarget,
                      slice,
                      slot,
                      {.sampler = &sampler});
}

void RenderPass::setFragmentSampler(const Sampler& sampler, int slot)
{
    bindNativeSampler(ShaderStage::Fragment, sampler, slot);
}

void RenderPass::setVertexSampler(const Sampler& sampler, int slot)
{
    bindNativeSampler(ShaderStage::Vertex, sampler, slot);
}

void RenderPass::setVertexAccelerationStructure(
    const TopLevelAccelerationStructure& structure, int slot)
{
    if (const auto* fallback = structure.computeFallback())
    {
        if (structure.isBuilt() && fallback->records() != nullptr)
            setVertexStorageBuffer(*fallback->records(), slot);

        return;
    }

    setNativeVertexAccelerationStructure(structure, slot);
}

void RenderPass::setFragmentAccelerationStructure(
    const TopLevelAccelerationStructure& structure, int slot)
{
    if (const auto* fallback = structure.computeFallback())
    {
        if (structure.isBuilt() && fallback->records() != nullptr)
            setFragmentStorageBuffer(*fallback->records(), slot);

        return;
    }

    setNativeFragmentAccelerationStructure(structure, slot);
}

void RenderPass::addParticipant(Participant& participant)
{
    participants.addIfNotThere(&participant);
}

void RenderPass::removeParticipant(Participant& participant)
{
    participants.removeAllMatches(&participant);
}

void RenderPass::drainParticipants()
{
    if (drained)
        return;

    drained = true;

    for (auto* participant: participants)
        participant->flushInto(*this);

    participants.clear();
}

void RenderPass::drawIndirect(const Buffer& arguments, std::int64_t offset)
{
    drawIndirect(arguments, offset, 1);
}

void RenderPass::drawIndexedIndirect(const Buffer& indices,
                                     IndexFormat format,
                                     const Buffer& arguments,
                                     std::int64_t offset)
{
    drawIndexedIndirect(BufferRange::of(indices), format, arguments, offset, 1);
}

void RenderPass::drawIndexedIndirect(const BufferRange& indices,
                                     IndexFormat format,
                                     const Buffer& arguments,
                                     std::int64_t offset)
{
    drawIndexedIndirect(indices, format, arguments, offset, 1);
}

void RenderPass::beginOcclusionQuery(int index, OcclusionMode mode)
{
    if (occlusionQueries == nullptr)
    {
        LOG("eacp: beginOcclusionQuery on a pass whose descriptor named no "
            "valid OcclusionQueries");
        return;
    }

    if (index < 0 || index >= occlusionQueries->size())
    {
        LOG("eacp: occlusion query ",
            index,
            " is outside a set of ",
            occlusionQueries->size());
        return;
    }

    if (openQuery >= 0)
    {
        LOG("eacp: occlusion query ",
            index,
            " begun while query ",
            openQuery,
            " is still open; one is open at a time");
        return;
    }

    for (const auto& used: usedQueries)
    {
        if (used.index == index)
        {
            LOG("eacp: occlusion query ",
                index,
                " was already counted in this pass; an index is begun once a "
                "pass");
            return;
        }
    }

    nativeBeginOcclusionQuery(index, mode);
    usedQueries.add(UsedQuery {index, mode});
    openQuery = index;
}

void RenderPass::endOcclusionQuery()
{
    if (openQuery < 0)
        return;

    nativeEndOcclusionQuery(openQuery, usedQueries.back().mode);
    openQuery = -1;
}
} // namespace eacp::GPU
