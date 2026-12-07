#include "../Common.h"

#include "VulkanContext.h"
#include "VulkanTypes.h"

#include <eacp/Core/Threads/Mutex.h>

namespace eacp::GPU
{
namespace
{
VkAttachmentDescription2 makeAttachment(VkFormat format,
                                        VkSampleCountFlagBits samples,
                                        VkAttachmentLoadOp load,
                                        VkAttachmentStoreOp store,
                                        VkImageLayout layout)
{
    VkAttachmentDescription2 attachment = {};
    attachment.sType = VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2;
    attachment.format = format;
    attachment.samples = samples;
    attachment.loadOp = load;
    attachment.storeOp = store;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = layout;
    attachment.finalLayout = layout;

    return attachment;
}

VkAttachmentReference2 makeReference(std::uint32_t index,
                                     VkImageLayout layout,
                                     VkImageAspectFlags aspect)
{
    VkAttachmentReference2 reference = {};
    reference.sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2;
    reference.attachment = index;
    reference.layout = layout;
    reference.aspectMask = aspect;

    return reference;
}

// Every layout is the one the dynamic path renders in, before and after: the
// barriers around the pass move the images, so the render pass moves nothing and
// its implicit external dependencies order nothing the barriers do not.
VkRenderPass makeRenderPass(VkDevice device, const VulkanRenderPassKey& key)
{
    const auto colorLayout = imageColorAttachment.layout;
    const auto depthLayout = imageDepthAttachment.layout;
    const auto depthAspect = depthAspectMask(key.stencil);

    auto attachments =
        std::array<VkAttachmentDescription2, 2 * maxColorAttachments + 2> {};
    auto count = std::uint32_t {0};

    auto colorReferences =
        std::array<VkAttachmentReference2, maxColorAttachments> {};
    auto resolveReferences =
        std::array<VkAttachmentReference2, maxColorAttachments> {};

    for (auto index = 0; index < key.colorCount; ++index)
    {
        colorReferences[index] =
            makeReference(count, colorLayout, VK_IMAGE_ASPECT_COLOR_BIT);
        attachments[count++] = makeAttachment(key.colorFormats[index],
                                              key.samples,
                                              key.colorLoads[index],
                                              key.colorStore,
                                              colorLayout);

        if (!key.colorResolve)
            continue;

        resolveReferences[index] =
            makeReference(count, colorLayout, VK_IMAGE_ASPECT_COLOR_BIT);
        attachments[count++] = makeAttachment(key.colorFormats[index],
                                              VK_SAMPLE_COUNT_1_BIT,
                                              VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                              VK_ATTACHMENT_STORE_OP_STORE,
                                              colorLayout);
    }

    const auto hasDepth = key.depthFormat != VK_FORMAT_UNDEFINED;
    auto depthIndex = VK_ATTACHMENT_UNUSED;
    auto depthResolveIndex = VK_ATTACHMENT_UNUSED;

    if (hasDepth)
    {
        depthIndex = count;
        auto& depth = attachments[count++];
        depth = makeAttachment(key.depthFormat,
                               key.samples,
                               key.depthLoad,
                               key.depthStore,
                               depthLayout);

        // The dynamic path hands the one attachment as depth and as stencil.
        if (key.stencil)
        {
            depth.stencilLoadOp = key.depthLoad;
            depth.stencilStoreOp = key.depthStore;
        }

        if (key.depthResolve)
        {
            depthResolveIndex = count;
            auto& resolve = attachments[count++];
            resolve = makeAttachment(key.depthFormat,
                                     VK_SAMPLE_COUNT_1_BIT,
                                     VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                     VK_ATTACHMENT_STORE_OP_STORE,
                                     depthLayout);

            if (key.stencil)
                resolve.stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
        }
    }

    const auto depthReference = makeReference(depthIndex, depthLayout, depthAspect);
    const auto depthResolveReference =
        makeReference(depthResolveIndex, depthLayout, depthAspect);

    VkSubpassDescriptionDepthStencilResolve depthResolve = {};
    depthResolve.sType = VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_DEPTH_STENCIL_RESOLVE;
    depthResolve.depthResolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
    depthResolve.stencilResolveMode =
        key.stencil ? VK_RESOLVE_MODE_SAMPLE_ZERO_BIT : VK_RESOLVE_MODE_NONE;
    depthResolve.pDepthStencilResolveAttachment = &depthResolveReference;

    VkSubpassDescription2 subpass = {};
    subpass.sType = VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2;
    subpass.pNext = key.depthResolve ? &depthResolve : nullptr;
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = static_cast<std::uint32_t>(key.colorCount);
    subpass.pColorAttachments = colorReferences.data();
    subpass.pResolveAttachments =
        key.colorResolve ? resolveReferences.data() : nullptr;
    subpass.pDepthStencilAttachment = hasDepth ? &depthReference : nullptr;

    VkRenderPassCreateInfo2 info = {};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2;
    info.attachmentCount = count;
    info.pAttachments = attachments.data();
    info.subpassCount = 1;
    info.pSubpasses = &subpass;

    auto renderPass = VkRenderPass {VK_NULL_HANDLE};

    if (const auto result = vkCreateRenderPass2(device, &info, nullptr, &renderPass);
        result != VK_SUCCESS)
    {
        LOG("Vulkan: vkCreateRenderPass2 failed (", (int) result, ")");
        return VK_NULL_HANDLE;
    }

    return renderPass;
}
} // namespace

VkRenderPass VulkanRenderPassCache::get(VkDevice device,
                                        const VulkanRenderPassKey& key)
{
    auto lock = Threads::ScopedLock {mutex};

    for (const auto& entry: renderPasses)
        if (entry.key == key)
            return entry.renderPass;

    const auto renderPass = makeRenderPass(device, key);

    if (renderPass != VK_NULL_HANDLE)
        renderPasses.add({key, renderPass});

    return renderPass;
}

VkFramebuffer VulkanRenderPassCache::getFramebuffer(VkDevice device,
                                                    VkRenderPass renderPass,
                                                    const Vector<VkImageView>& views,
                                                    std::uint32_t width,
                                                    std::uint32_t height,
                                                    std::uint32_t layers)
{
    auto lock = Threads::ScopedLock {mutex};

    for (const auto& entry: framebuffers)
        if (entry.renderPass == renderPass && entry.width == width
            && entry.height == height && entry.layers == layers
            && entry.views == views)
            return entry.framebuffer;

    VkFramebufferCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    info.renderPass = renderPass;
    info.attachmentCount = static_cast<std::uint32_t>(views.size());
    info.pAttachments = views.data();
    info.width = width;
    info.height = height;
    info.layers = layers;

    auto framebuffer = VkFramebuffer {VK_NULL_HANDLE};

    if (const auto result =
            vkCreateFramebuffer(device, &info, nullptr, &framebuffer);
        result != VK_SUCCESS)
    {
        LOG("Vulkan: vkCreateFramebuffer failed (", (int) result, ")");
        return VK_NULL_HANDLE;
    }

    framebuffers.add({renderPass, views, width, height, layers, framebuffer});
    return framebuffer;
}

void VulkanRenderPassCache::forgetView(VkDevice device, VkImageView view)
{
    auto lock = Threads::ScopedLock {mutex};

    auto kept = Vector<FramebufferEntry> {};

    for (auto& entry: framebuffers)
    {
        if (entry.views.contains(view))
            vkDestroyFramebuffer(device, entry.framebuffer, nullptr);
        else
            kept.add(std::move(entry));
    }

    framebuffers = std::move(kept);
}

void VulkanRenderPassCache::destroyAll(VkDevice device)
{
    auto lock = Threads::ScopedLock {mutex};

    for (const auto& entry: framebuffers)
        vkDestroyFramebuffer(device, entry.framebuffer, nullptr);

    for (const auto& entry: renderPasses)
        vkDestroyRenderPass(device, entry.renderPass, nullptr);

    framebuffers.clear();
    renderPasses.clear();
}

// Load and store ops and resolves do not decide compatibility for a render pass
// of one subpass, so one pass per set of formats serves every pipeline.
VkRenderPass
    VulkanShared::compatibleRenderPass(std::span<const VkFormat> colorFormats,
                                       int samples,
                                       VkFormat depthFormat,
                                       bool stencil)
{
    auto key = VulkanRenderPassKey {};
    key.colorCount = static_cast<int>(colorFormats.size());
    key.samples = toVkSampleCount(samples);
    key.colorResolve = samples > 1;
    key.depthFormat = depthFormat;
    key.stencil = stencil;

    for (auto index = 0; index < key.colorCount; ++index)
    {
        key.colorFormats[index] = colorFormats[index];
        key.colorLoads[index] = VK_ATTACHMENT_LOAD_OP_LOAD;
    }

    if (depthFormat != VK_FORMAT_UNDEFINED)
    {
        key.depthLoad = VK_ATTACHMENT_LOAD_OP_LOAD;
        key.depthStore = VK_ATTACHMENT_STORE_OP_STORE;
    }

    return renderPasses.get(device, key);
}

void VulkanShared::destroyImageView(VkImageView view)
{
    if (view == VK_NULL_HANDLE || device == VK_NULL_HANDLE)
        return;

    if (renderPassPath)
        renderPasses.forgetView(device, view);

    vkDestroyImageView(device, view, nullptr);
}

VulkanRenderPassBegin
    prepareVulkanRenderPass(const VkRenderingInfo& rendering,
                            std::span<VulkanTextureData* const> targets,
                            VkFormat depthFormat)
{
    auto& shared = getVulkanShared();

    const auto& first = *targets[0];
    const auto* depth = rendering.pDepthAttachment;

    auto key = VulkanRenderPassKey {};
    key.colorCount = static_cast<int>(rendering.colorAttachmentCount);
    key.samples = toVkSampleCount(first.isMultisampled() ? first.sampleCount : 1);
    key.colorStore = rendering.pColorAttachments[0].storeOp;
    key.colorResolve =
        rendering.pColorAttachments[0].resolveImageView != VK_NULL_HANDLE;

    auto begin = VulkanRenderPassBegin {};
    begin.renderArea = rendering.renderArea;

    auto views = Vector<VkImageView> {};

    for (auto index = 0; index < key.colorCount; ++index)
    {
        const auto& color = rendering.pColorAttachments[index];

        key.colorFormats[index] = targets[(std::size_t) index]->format;
        key.colorLoads[index] = color.loadOp;

        views.add(color.imageView);
        begin.clearValues.add(color.clearValue);

        if (key.colorResolve)
        {
            views.add(color.resolveImageView);
            begin.clearValues.add(VkClearValue {});
        }
    }

    if (depth != nullptr)
    {
        key.depthFormat = depthFormat;
        key.stencil = rendering.pStencilAttachment != nullptr;
        key.depthLoad = depth->loadOp;
        key.depthStore = depth->storeOp;
        key.depthResolve = depth->resolveImageView != VK_NULL_HANDLE;

        views.add(depth->imageView);
        begin.clearValues.add(depth->clearValue);

        if (key.depthResolve)
        {
            views.add(depth->resolveImageView);
            begin.clearValues.add(VkClearValue {});
        }
    }

    begin.renderPass = shared.getRenderPasses().get(shared.getDevice(), key);

    if (begin.renderPass == VK_NULL_HANDLE)
        return {};

    begin.framebuffer =
        shared.getRenderPasses().getFramebuffer(shared.getDevice(),
                                                begin.renderPass,
                                                views,
                                                rendering.renderArea.extent.width,
                                                rendering.renderArea.extent.height,
                                                rendering.layerCount);

    return begin;
}

void beginVulkanRenderPass(VkCommandBuffer commandBuffer,
                           const VulkanRenderPassBegin& begin)
{
    VkRenderPassBeginInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    info.renderPass = begin.renderPass;
    info.framebuffer = begin.framebuffer;
    info.renderArea = begin.renderArea;
    info.clearValueCount = static_cast<std::uint32_t>(begin.clearValues.size());
    info.pClearValues = begin.clearValues.data();

    vkCmdBeginRenderPass(commandBuffer, &info, VK_SUBPASS_CONTENTS_INLINE);
}
} // namespace eacp::GPU
