#include "ComputePass.h"

#include "../Buffer/Buffer.h"
#include "../Pipeline/ComputePipeline.h"
#include "../Texture/Sampler.h"
#include "../Vulkan/VulkanAccelerationStructures.h"
#include "../Vulkan/VulkanTypes.h"

#include <memory>

namespace eacp::GPU
{
struct ComputePass::Native
{
    Native(void* encoderHandle, DispatchOrder dispatchOrder)
        : encoder(static_cast<VulkanComputeEncoder*>(encoderHandle))
        , order(dispatchOrder)
    {
    }

    bool canRecord() const { return encoder != nullptr && pipeline != nullptr; }

    bool isConcurrent() const { return order == DispatchOrder::Concurrent; }

    VkCommandBuffer commandBuffer() const { return encoder->commands->buffer; }

    // level < 0 is every level, the texture's own sampled view.
    void bindInputTexture(const Texture& texture,
                          int slot,
                          VkSampler sampler,
                          int level = -1,
                          bool asArray = false)
    {
        if (!encoder || slot < 0 || slot >= maxComputeTextureSlots
            || sampler == VK_NULL_HANDLE)
            return;

        auto* data = static_cast<VulkanTextureData*>(texture.nativeTexture());

        if (data == nullptr || !data->isValid())
            return;

        const auto view = asArray     ? vulkanSampledArrayView(*data, level)
                          : level < 0 ? data->sampledView
                                      : vulkanLevelView(*data, false, level);

        if (view == VK_NULL_HANDLE)
            return;

        // A computeWrite texture rests in GENERAL, which a sampled read is legal
        // in, so a kernel reading one level and writing another needs no second
        // layout.
        const auto& target = data->restingUse();
        transitionTextureForUse(commandBuffer(), *data, target);

        textures[slot] = {sampler, view, target.layout};
        sampledTextures |= 1u << slot;
        storageTextures &= ~(1u << slot);
    }

    // The whole plane at slice -1, one slice's 2D view otherwise.
    void bindDepthTexture(const Texture& renderTarget,
                          int slot,
                          VkSampler sampler,
                          int slice = -1)
    {
        if (!encoder || slot < 0 || slot >= maxComputeTextureSlots
            || sampler == VK_NULL_HANDLE)
            return;

        auto* data = static_cast<VulkanTextureData*>(renderTarget.nativeTexture());

        if (data == nullptr || !data->hasSampleableDepth())
            return;

        const auto view =
            slice < 0 ? data->depthReadView : vulkanDepthSliceView(*data, slice);

        if (view == VK_NULL_HANDLE)
            return;

        textures[slot] = {sampler, view, imageDepthSampled.layout};
        sampledTextures |= 1u << slot;
        storageTextures &= ~(1u << slot);
    }

    // A sampler descriptor at the slot's binding, for a kernel declaring a
    // lone `sampler` there; the image the slot may also hold is untouched.
    void bindSampler(int slot, VkSampler sampler)
    {
        if (!encoder || slot < 0 || slot >= maxComputeTextureSlots
            || sampler == VK_NULL_HANDLE)
            return;

        textures[slot].sampler = sampler;
        samplers |= 1u << slot;
    }

    // Which binds a write of `type` may take. A separate image reads the
    // sampled bind's view and ignores its sampler.
    std::uint32_t boundSlotsOf(VkDescriptorType type) const
    {
        switch (type)
        {
            case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
            case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
                return sampledTextures;
            case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
                return storageTextures;
            case VK_DESCRIPTOR_TYPE_SAMPLER:
                return samplers;
            default:
                return 0u;
        }
    }

    void orderAfterDispatch(VkCommandBuffer buffer) const
    {
        if (!isConcurrent())
            barrierAfterDispatch(buffer);
    }

    void recordBarrier() const
    {
        if (encoder != nullptr && encoder->commands != nullptr)
            barrierAfterDispatch(encoder->commands->buffer);
    }

    // Writes have to land before the set is bound, so binds are collected and
    // written here, at the dispatch, where the pipeline's layout is known.
    bool bindDescriptors()
    {
        auto& commands = *encoder->commands;

        auto set =
            commands.context->allocateDescriptorSet(commands, pipeline->setLayout);

        if (set == VK_NULL_HANDLE)
            return false;

        // Every slot the layout has is written: the device may not leave a
        // slot the kernel uses empty, so one nothing was bound to - or whose
        // bind was refused - takes a placeholder.
        const auto& placeholders = getVulkanShared().getPlaceholders();

        VkWriteDescriptorSet
            writes[maxComputeBufferSlots + maxComputeTextureSlots + 1] = {};
        const auto placeholderBuffer = placeholders.storageBuffer();
        const auto bufferSlots = vulkanComputeBufferSlots();
        auto writeCount = std::uint32_t {0};

        // A slot the kernel declares an acceleration structure at takes the
        // structure bound there, or the empty placeholder scene.
        VkWriteDescriptorSetAccelerationStructureKHR
            structureInfos[maxComputeBufferSlots] = {};

        for (auto slot = 0; slot < bufferSlots; ++slot)
        {
            const auto structureSlots = pipeline->accelerationStructureSlots;
            const auto type = bufferSlotDescriptorType(structureSlots, slot);

            auto& write = writes[writeCount++];
            write = makeDescriptorWrite(set, vulkanComputeBufferBinding(slot), type);

            if (isAccelerationStructureSlot(structureSlots, slot))
            {
                const auto isBound = (boundStructures & (1u << slot)) != 0;
                pointAtAccelerationStructure(
                    write,
                    structureInfos[slot],
                    isBound ? structures[slot]
                            : placeholders.accelerationStructure());
                continue;
            }

            const auto isBound = (boundBuffers & (1u << slot)) != 0;
            write.pBufferInfo = isBound ? &buffers[slot] : &placeholderBuffer;
        }

        // The type the kernel declared is the only type a write to that binding
        // may name, so a bind made the other way is replaced.
        for (auto slot = 0; slot < maxComputeTextureSlots; ++slot)
        {
            if (!pipeline->textures.has(slot))
                continue;

            const auto type = pipeline->textures.typeAt(slot);
            const auto isBound = (boundSlotsOf(type) & (1u << slot)) != 0;

            // A slot whose shape the device could not make stays unwritten:
            // reading it is undefined, as under partially bound descriptors,
            // and the shape was logged when the kernel was built.
            if (!isBound && !pipeline->textures.hasPlaceholder(slot))
                continue;

            auto& write = writes[writeCount++];
            write =
                makeDescriptorWrite(set, vulkanComputeTextureBinding(slot), type);
            write.pImageInfo =
                isBound ? &textures[slot] : &pipeline->textures.placeholderAt(slot);
        }

        const auto uniformInfo = getUniformBufferInfo(uniforms, placeholders);

        auto& uniformWrite = writes[writeCount++];
        uniformWrite =
            makeDescriptorWrite(set,
                                vulkanComputeUniformBinding,
                                VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC);
        uniformWrite.pBufferInfo = &uniformInfo;

        vkUpdateDescriptorSets(
            commands.context->getDevice(), writeCount, writes, 0, nullptr);

        // Zero for the placeholder, which is the invalid range's offset.
        const auto dynamicOffset = static_cast<std::uint32_t>(uniforms.offset);

        vkCmdBindDescriptorSets(commands.buffer,
                                VK_PIPELINE_BIND_POINT_COMPUTE,
                                pipeline->layout,
                                0,
                                1,
                                &set,
                                1,
                                &dynamicOffset);
        return true;
    }

    std::unique_ptr<VulkanComputeEncoder> encoder;

    DispatchOrder order = DispatchOrder::Serial;

    const VulkanComputePipeline* pipeline = nullptr;

    VkDescriptorBufferInfo buffers[maxComputeBufferSlots] = {};
    std::uint32_t boundBuffers = 0;

    VkAccelerationStructureKHR structures[maxComputeBufferSlots] = {};
    std::uint32_t boundStructures = 0;

    VkDescriptorImageInfo textures[maxComputeTextureSlots] = {};
    std::uint32_t sampledTextures = 0;
    std::uint32_t storageTextures = 0;
    std::uint32_t samplers = 0;

    ConstantRange uniforms;
};

ComputePass::ComputePass(void* encoder, DispatchOrder order)
    : impl(encoder, order)
{
}

ComputePass::~ComputePass()
{
    end();
}

void ComputePass::encodePipeline(const ComputePipeline& pipeline)
{
    boundGroup = pipeline.threadGroupShape();
    boundPipeline = false;

    if (!impl->encoder)
        return;

    auto* state = static_cast<VulkanComputePipeline*>(pipeline.nativeState());

    if (state == nullptr || state->pipeline == VK_NULL_HANDLE)
        return;

    boundPipeline = true;
    impl->pipeline = state;
    vkCmdBindPipeline(
        impl->commandBuffer(), VK_PIPELINE_BIND_POINT_COMPUTE, state->pipeline);
}

void ComputePass::setInputBuffer(const Buffer& buffer, int slot)
{
    setInputBuffer(BufferRange::of(buffer), slot);
}

void ComputePass::setInputBuffer(const BufferRange& range, int slot)
{
    if (!impl->encoder || slot < 0 || slot >= vulkanComputeBufferSlots()
        || range.buffer == nullptr)
        return;

    auto* data = static_cast<VulkanBufferData*>(range.buffer->nativeBuffer());
    const auto info = vulkanStorageBufferInfo(data, range);

    if (info.buffer == VK_NULL_HANDLE)
        return;

    transitionForUse(*impl->encoder->commands, *data, bufferShaderRead);

    impl->buffers[slot] = info;
    impl->boundBuffers |= 1u << slot;
}

void ComputePass::setOutputBuffer(const Buffer& buffer, int slot)
{
    setOutputBuffer(BufferRange::of(buffer), slot);
}

void ComputePass::setOutputBuffer(const BufferRange& range, int slot)
{
    if (!impl->encoder || slot < 0 || slot >= vulkanComputeBufferSlots()
        || range.buffer == nullptr)
        return;

    auto* data = static_cast<VulkanBufferData*>(range.buffer->nativeBuffer());
    const auto info = vulkanStorageBufferInfo(data, range);

    if (info.buffer == VK_NULL_HANDLE)
        return;

    transitionForUse(*impl->encoder->commands, *data, bufferShaderWrite);

    impl->buffers[slot] = info;
    impl->boundBuffers |= 1u << slot;
}

// The build that made it put the barrier a ray query needs behind it, so the
// bind records nothing.
void ComputePass::setNativeAccelerationStructure(
    const TopLevelAccelerationStructure& structure, int slot)
{
    if (!impl->encoder || slot < 0 || slot >= vulkanComputeBufferSlots()
        || !structure.isBuilt())
        return;

    const auto* data =
        static_cast<VulkanAccelerationStructureData*>(structure.nativeStructure());

    if (data == nullptr)
        return;

    impl->structures[slot] = data->structure;
    impl->boundStructures |= 1u << slot;
}

void ComputePass::setInputTexture(const Texture& texture,
                                  int slot,
                                  TextureSampling sampling)
{
    impl->bindInputTexture(texture, slot, getVulkanShared().getSampler(sampling));
}

void ComputePass::setInputTexture(const Texture& texture,
                                  int slot,
                                  const Sampler& sampler)
{
    impl->bindInputTexture(texture, slot, toVkSampler(sampler));
}

void ComputePass::setSampler(const Sampler& sampler, int slot)
{
    impl->bindSampler(slot, toVkSampler(sampler));
}

void ComputePass::setOutputTexture(const Texture& texture, int slot)
{
    if (!impl->encoder || slot < 0 || slot >= maxComputeTextureSlots)
        return;

    auto* data = static_cast<VulkanTextureData*>(texture.nativeTexture());

    if (data == nullptr || !data->isValid() || !data->isComputeWritable())
        return;

    transitionTextureForUse(impl->commandBuffer(), *data, imageStorage);

    impl->textures[slot] = {VK_NULL_HANDLE, data->storageView, imageStorage.layout};
    impl->storageTextures |= 1u << slot;
    impl->sampledTextures &= ~(1u << slot);
}

void ComputePass::setInputTextureLevel(const Texture& texture,
                                       int slot,
                                       int level,
                                       TextureSampling sampling)
{
    if (level < 0)
        return;

    impl->bindInputTexture(
        texture, slot, getVulkanShared().getSampler(sampling), level);
}

void ComputePass::setOutputTextureLevel(const Texture& texture, int slot, int level)
{
    if (!impl->encoder || slot < 0 || slot >= maxComputeTextureSlots)
        return;

    auto* data = static_cast<VulkanTextureData*>(texture.nativeTexture());

    if (data == nullptr || !data->isValid() || !data->isComputeWritable())
        return;

    const auto view = vulkanLevelView(*data, true, level);

    if (view == VK_NULL_HANDLE)
        return;

    transitionTextureForUse(impl->commandBuffer(), *data, imageStorage);

    impl->textures[slot] = {VK_NULL_HANDLE, view, imageStorage.layout};
    impl->storageTextures |= 1u << slot;
    impl->sampledTextures &= ~(1u << slot);
}

void ComputePass::setInputTextureAsArray(const Texture& texture,
                                         int slot,
                                         int level,
                                         TextureSampling sampling)
{
    if (texture.kind() == TextureType::TwoDArray)
    {
        setInputTextureLevel(texture, slot, level, sampling);
        return;
    }

    if (level < 0)
        return;

    impl->bindInputTexture(
        texture, slot, getVulkanShared().getSampler(sampling), level, true);
}

// A cube's storage view is a 2D array of its slices already.
void ComputePass::setOutputTextureAsArray(const Texture& texture,
                                          int slot,
                                          int level)
{
    const auto kind = texture.kind();

    if (kind == TextureType::TwoDArray || kind == TextureType::Cube
        || kind == TextureType::CubeArray)
        setOutputTextureLevel(texture, slot, level);
}

// The read view the render pass's depth binds use, level 0 of every layer as
// the kind's view type, in the layout the pass that drew it left it in.
void ComputePass::setInputDepthTexture(const Texture& renderTarget,
                                       int slot,
                                       TextureSampling sampling)
{
    impl->bindDepthTexture(
        renderTarget, slot, getVulkanShared().getSampler(sampling));
}

void ComputePass::setInputDepthTexture(const Texture& renderTarget,
                                       int slot,
                                       const Sampler& sampler)
{
    impl->bindDepthTexture(renderTarget, slot, toVkSampler(sampler));
}

void ComputePass::setInputDepthTextureSlice(const Texture& renderTarget,
                                            int slice,
                                            int slot,
                                            TextureSampling sampling)
{
    impl->bindDepthTexture(
        renderTarget, slot, getVulkanShared().getSampler(sampling), slice);
}

void ComputePass::setInputDepthTextureSlice(const Texture& renderTarget,
                                            int slice,
                                            int slot,
                                            const Sampler& sampler)
{
    impl->bindDepthTexture(renderTarget, slot, toVkSampler(sampler), slice);
}

void ComputePass::setBytes(const void* data, std::int64_t bytes, int slot)
{
    if (!impl->encoder || bytes <= 0 || slot < 0 || slot >= maxUniformSlots)
        return;

    auto& commands = *impl->encoder->commands;
    impl->uniforms =
        commands.context->uploadConstants(commands, data, (std::size_t) bytes);
}

void ComputePass::encodeDispatch(int count)
{
    if (!impl->canRecord() || !boundPipeline || count <= 0)
        return;

    if (!impl->bindDescriptors())
        return;

    const auto width = static_cast<std::uint32_t>(groupFor1D().x);
    const auto groups = (static_cast<std::uint32_t>(count) + width - 1) / width;

    auto commandBuffer = impl->commandBuffer();
    vkCmdDispatch(commandBuffer, groups, 1, 1);
    impl->orderAfterDispatch(commandBuffer);
}

void ComputePass::encodeDispatch(int width, int height)
{
    if (!impl->canRecord() || !boundPipeline || width <= 0 || height <= 0)
        return;

    if (!impl->bindDescriptors())
        return;

    const auto group = groupFor2D();
    const auto sizeX = static_cast<std::uint32_t>(group.x);
    const auto sizeY = static_cast<std::uint32_t>(group.y);
    const auto groupsX = (static_cast<std::uint32_t>(width) + sizeX - 1) / sizeX;
    const auto groupsY = (static_cast<std::uint32_t>(height) + sizeY - 1) / sizeY;

    auto commandBuffer = impl->commandBuffer();
    vkCmdDispatch(commandBuffer, groupsX, groupsY, 1);
    impl->orderAfterDispatch(commandBuffer);
}

void ComputePass::encodeDispatch(int width, int height, int depth)
{
    if (!impl->canRecord() || !boundPipeline || width <= 0 || height <= 0
        || depth <= 0)
        return;

    if (!impl->bindDescriptors())
        return;

    const auto group = groupFor3D();
    const auto sizeX = static_cast<std::uint32_t>(group.x);
    const auto sizeY = static_cast<std::uint32_t>(group.y);
    const auto sizeZ = static_cast<std::uint32_t>(group.z);
    const auto groupsX = (static_cast<std::uint32_t>(width) + sizeX - 1) / sizeX;
    const auto groupsY = (static_cast<std::uint32_t>(height) + sizeY - 1) / sizeY;
    const auto groupsZ = (static_cast<std::uint32_t>(depth) + sizeZ - 1) / sizeZ;

    auto commandBuffer = impl->commandBuffer();
    vkCmdDispatch(commandBuffer, groupsX, groupsY, groupsZ);
    impl->orderAfterDispatch(commandBuffer);
}

void ComputePass::encodeDispatchIndirect(const Buffer& arguments,
                                         std::int64_t offsetInBytes)
{
    if (!impl->canRecord() || !boundPipeline || offsetInBytes < 0
        || offsetInBytes % 4 != 0
        || offsetInBytes
               > arguments.size() - (std::int64_t) sizeof(DispatchArguments))
        return;

    auto* data = static_cast<VulkanBufferData*>(arguments.nativeBuffer());

    if (data == nullptr || data->buffer == VK_NULL_HANDLE)
        return;

    // The arguments come out of a kernel that may still be running, and the
    // transition below says nothing about a buffer already in the state it
    // wants.
    if (impl->isConcurrent())
        impl->recordBarrier();

    transitionForUse(*impl->encoder->commands, *data, bufferIndirectRead);

    if (!impl->bindDescriptors())
        return;

    auto commandBuffer = impl->commandBuffer();
    vkCmdDispatchIndirect(
        commandBuffer, data->buffer, static_cast<VkDeviceSize>(offsetInBytes));
    impl->orderAfterDispatch(commandBuffer);
}

void ComputePass::encodeBarrier()
{
    if (impl->isConcurrent())
        impl->recordBarrier();
}

// A concurrent pass owes the rest of the recording what the per-dispatch
// barriers owed it in a serial one, so the last dispatches are ordered here
// against whatever the next pass or a readback copy does.
void ComputePass::end()
{
    if (impl->encoder)
    {
        if (impl->isConcurrent())
            impl->recordBarrier();

        endTimedPass(*impl->encoder);
    }

    impl->encoder.reset();
    impl->pipeline = nullptr;
}
} // namespace eacp::GPU
