#include "GPUView.h"

#include "../Device/Device.h"
#include "../Frame/Frame.h"
#include "../Texture/Texture.h"
#include "../Vulkan/VulkanSurface.h"
#include "../Vulkan/VulkanTypes.h"

#include <eacp/Core/Threads/AsyncScope.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/Graphics/Helpers/DisplayLink.h>
#include <eacp/Graphics/Image/Image.h>
#include <eacp/Graphics/Image/ImageOps.h>
#include <eacp/Graphics/View/View-Linux.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>

namespace eacp::GPU
{
namespace
{
constexpr auto acquireTimeoutNanoseconds = std::uint64_t {100000000};
constexpr auto firstRepaintRetryDelay = Time::MS {16};
constexpr auto longestRepaintRetryDelay = Time::MS {1000};

VkCompositeAlphaFlagBitsKHR
    chooseCompositeAlpha(const VkSurfaceCapabilitiesKHR& capabilities,
                         bool transparent)
{
    const auto offered = capabilities.supportedCompositeAlpha;

    if (transparent && (offered & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR) != 0)
        return VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;

    if ((offered & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) != 0)
        return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;

    for (auto bit = std::uint32_t {1}; bit != 0; bit <<= 1)
        if ((offered & bit) != 0)
            return static_cast<VkCompositeAlphaFlagBitsKHR>(bit);

    return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
}

VkSurfaceTransformFlagBitsKHR
    chooseTransform(const VkSurfaceCapabilitiesKHR& capabilities)
{
    if ((capabilities.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
        != 0)
        return VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;

    return capabilities.currentTransform;
}

bool isQuarterTurn(VkSurfaceTransformFlagsKHR transform)
{
    constexpr auto quarterTurns = VkSurfaceTransformFlagsKHR {
        VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR
        | VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR
        | VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_90_BIT_KHR
        | VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_270_BIT_KHR};

    return (transform & quarterTurns) != 0;
}
} // namespace

struct GPUView::Native
{
    explicit Native(GPUView& viewToUse)
        : view(viewToUse)
        , record(Graphics::requestViewSurface(viewToUse))
    {
        record.onAvailable = [this] { surfaceAvailable(); };
        record.onLost = [this] { surfaceLost(); };
        record.onResized = [this] { surfaceResized(); };
        record.onRepaint = [this] { repaintOnDemand(); };
        record.onFrameDone = [this] { frameCallbackArrived(); };
    }

    ~Native()
    {
        // The record outlives this; onLost fires from ~View, after it is gone.
        record.onAvailable = [] {};
        record.onLost = [] {};
        record.onResized = [] {};
        record.onRepaint = [] {};
        record.onFrameDone = [] {};

        stopContinuous();
        destroySwapchain();
        destroySurface();
    }

    void surfaceAvailable()
    {
        if (deviceLost || !createSurface())
            return;

        swapchainStale = false;
        companionsStale = false;

        if (!createSwapchain())
        {
            destroySwapchain();
            destroySurface();
            return;
        }

        if (continuous)
            continuousTick(true);
        else
            render();
    }

    // Runs before the native surface is destroyed.
    void surfaceLost()
    {
        destroySwapchain();
        destroySurface();
    }

    void surfaceResized()
    {
        swapchainStale = true;

        view.repaint();
    }

    void frameCallbackArrived()
    {
        ++skippedTickGeneration;
        watchdogTickUnanswered = false;

        if (continuous)
            continuousTick(false);
    }

    void watchSkippedTick()
    {
        if (watchdogTickUnanswered)
            return;

        const auto generation = ++skippedTickGeneration;
        const auto margin = Time::MS {50};
        const auto interval = Time::MS {1000 / std::max(maxFps, 1)};

        async.callAfter(interval + margin,
                        [this, generation]
                        {
                            if (generation != skippedTickGeneration)
                                return;

                            if (!continuous || !record.frameCallbackPending)
                                return;

                            watchdogTickUnanswered = true;
                            continuousTick(false);
                        });
    }

    float surfaceScale() const
    {
        if (record.handle.isValid() && record.scale > 0.f)
            return record.scale;

        return Graphics::linuxDefaultBackingScale;
    }

    float effectiveScale() const { return surfaceScale() * appliedRenderScale; }

    void notifyScaleChange()
    {
        if (!record.handle.isValid())
            return;

        const auto scale = effectiveScale();
        const auto changed = backingScale > 0.f && scale != backingScale;
        backingScale = scale;

        if (changed)
            view.onBackingScaleChanged(scale);
    }

    void startContinuous()
    {
        stampedTick = Threads::DisplayLink::timedTick(
            [this](Threads::FrameTime time)
            {
                view.update(time);
                render();
            });

        pacingStarted = false;
        continuousTick(true);
    }

    void stopContinuous()
    {
        stampedTick = [] {};
        pacingStarted = false;
        ++skippedTickGeneration;
    }

    bool tickIsDue()
    {
        if (maxFps <= 0)
        {
            pacingStarted = false;
            return true;
        }

        const auto interval = 1.0 / static_cast<double>(maxFps);
        const auto now = Time::Instant::now();

        if (!pacingStarted)
        {
            pacingStarted = true;
            lastTick = now;
            accumulated = interval;
        }

        const auto period = (now - lastTick).seconds();
        lastTick = now;
        accumulated += period;

        const auto halfTickGrace = period * 0.5;

        if (accumulated + halfTickGrace < interval)
            return false;

        accumulated = std::min(accumulated - interval, interval * 0.5);
        return true;
    }

    void continuousTick(bool force)
    {
        if (!continuous)
            return;

        if (swapchain == VK_NULL_HANDLE)
            return;

        if (!force && !tickIsDue())
        {
            record.requestFrameCallback();
            watchSkippedTick();
            return;
        }

        stampedTick();
    }

    bool createSurface()
    {
        auto& shared = getVulkanShared();

        if (!shared.supportsPresentation())
        {
            reportNoPresentation();
            return false;
        }

        if (vkSurface != VK_NULL_HANDLE)
            return true;

        if (!createWindowSystemSurface(
                shared.getInstance(), record.handle, vkSurface))
        {
            vkSurface = VK_NULL_HANDLE;
            return false;
        }

        auto presentable = VkBool32 {VK_FALSE};
        vkGetPhysicalDeviceSurfaceSupportKHR(shared.getPhysicalDevice(),
                                             shared.getQueueFamily(),
                                             vkSurface,
                                             &presentable);

        if (presentable == VK_TRUE && surfaceAnswers(shared.getPhysicalDevice()))
            return true;

        reportUnpresentableSurface(shared.getAdapterName());

        destroySurface();
        return false;
    }

    bool surfaceAnswers(VkPhysicalDevice physical) const
    {
        VkSurfaceCapabilitiesKHR capabilities = {};

        return vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
                   physical, vkSurface, &capabilities)
               == VK_SUCCESS;
    }

    static void reportUnpresentableSurface(const std::string& adapter)
    {
        LOG("Vulkan: ",
            adapter,
            " cannot present to this window, so the view renders off-screen "
            "only. A hardware driver presents through DRI3 on X11 and "
            "zwp_linux_dmabuf_v1 on Wayland, which Xvfb, Xvnc, a forwarded X "
            "connection and a software-rendered compositor do not offer; "
            "MESA_VK_WSI_DEBUG=sw presents through shared memory instead, and "
            "EACP_VK_SOFTWARE=1 picks a CPU device");
    }

    void destroySurface()
    {
        if (vkSurface == VK_NULL_HANDLE)
            return;

        vkDestroySurfaceKHR(getVulkanShared().getInstance(), vkSurface, nullptr);
        vkSurface = VK_NULL_HANDLE;
    }

    static void reportNoPresentation()
    {
        LOG_ONCE("Vulkan: no swapchain support on this device, so a GPUView "
                 "renders off-screen only");
    }

    VkSurfaceFormatKHR chooseFormat(VkPhysicalDevice physical) const
    {
        auto count = std::uint32_t {0};
        vkGetPhysicalDeviceSurfaceFormatsKHR(physical, vkSurface, &count, nullptr);

        auto formats = Vector<VkSurfaceFormatKHR> {};
        formats.resize(static_cast<int>(count));
        vkGetPhysicalDeviceSurfaceFormatsKHR(
            physical, vkSurface, &count, formats.data());

        if (formats.empty())
            return {};

        for (const auto& format: formats)
            if (format.format == VK_FORMAT_B8G8R8A8_UNORM
                && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                return format;

        return formats[0];
    }

    VkPresentModeKHR choosePresentMode(VkPhysicalDevice physical) const
    {
        auto count = std::uint32_t {0};
        vkGetPhysicalDeviceSurfacePresentModesKHR(
            physical, vkSurface, &count, nullptr);

        auto modes = Vector<VkPresentModeKHR> {};
        modes.resize(static_cast<int>(count));
        vkGetPhysicalDeviceSurfacePresentModesKHR(
            physical, vkSurface, &count, modes.data());

        for (auto mode: modes)
            if (mode == VK_PRESENT_MODE_MAILBOX_KHR)
                return VK_PRESENT_MODE_MAILBOX_KHR;

        return VK_PRESENT_MODE_FIFO_KHR;
    }

    VkExtent2D windowExtent(VkSurfaceTransformFlagBitsKHR transform) const
    {
        auto extent = VkExtent2D {static_cast<std::uint32_t>(record.pixelWidth),
                                  static_cast<std::uint32_t>(record.pixelHeight)};

        if (isQuarterTurn(transform))
            std::swap(extent.width, extent.height);

        return extent;
    }

    VkExtent2D chooseExtent(const VkSurfaceCapabilitiesKHR& capabilities,
                            VkSurfaceTransformFlagBitsKHR transform) const
    {
        const auto hasWindowSize = record.pixelWidth > 0 && record.pixelHeight > 0;
        const auto undefined = capabilities.currentExtent.width == 0xFFFFFFFFu;
        const auto rotates = isQuarterTurn(capabilities.supportedTransforms);

        if (undefined && !hasWindowSize)
            return {};

        auto extent = hasWindowSize && (undefined || rotates)
                          ? windowExtent(transform)
                          : capabilities.currentExtent;

        return clampExtent(extent, capabilities);
    }

    static VkExtent2D clampExtent(VkExtent2D extent,
                                  const VkSurfaceCapabilitiesKHR& capabilities)
    {
        extent.width = std::clamp(extent.width,
                                  capabilities.minImageExtent.width,
                                  capabilities.maxImageExtent.width);
        extent.height = std::clamp(extent.height,
                                   capabilities.minImageExtent.height,
                                   capabilities.maxImageExtent.height);

        return extent;
    }

    static std::uint32_t scaledSide(std::uint32_t side, float scale)
    {
        const auto scaled = std::lround(static_cast<float>(side) * scale);

        return static_cast<std::uint32_t>(std::max(scaled, 1L));
    }

    bool canRenderBelowFullSize(VkExtent2D full) const
    {
        const auto isEmpty = full.width == 0 || full.height == 0;

        return !isEmpty && record.stretchesBuffer && requestedRenderScale < 1.f;
    }

    VkExtent2D applyRenderScale(VkExtent2D full,
                                const VkSurfaceCapabilitiesKHR& capabilities)
    {
        appliedRenderScale = 1.f;

        if (!canRenderBelowFullSize(full))
            return full;

        const auto scaled =
            VkExtent2D {scaledSide(full.width, requestedRenderScale),
                        scaledSide(full.height, requestedRenderScale)};
        const auto clamped = clampExtent(scaled, capabilities);

        if (clamped.width != scaled.width || clamped.height != scaled.height)
            return full;

        appliedRenderScale = requestedRenderScale;
        return scaled;
    }

    bool createSwapchain()
    {
        auto& shared = getVulkanShared();
        const auto physical = shared.getPhysicalDevice();
        const auto vulkanDevice = shared.getDevice();

        if (vkSurface == VK_NULL_HANDLE || vulkanDevice == VK_NULL_HANDLE)
            return false;

        VkSurfaceCapabilitiesKHR capabilities = {};

        if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
                physical, vkSurface, &capabilities)
            != VK_SUCCESS)
            return false;

        const auto transform = chooseTransform(capabilities);
        const auto previousScale = appliedRenderScale;
        const auto extent =
            applyRenderScale(chooseExtent(capabilities, transform), capabilities);

        if (extent.width == 0 || extent.height == 0)
            return false;

        const auto format = chooseFormat(physical);

        if (format.format == VK_FORMAT_UNDEFINED)
            return false;

        auto imageCount = capabilities.minImageCount + 1;

        if (capabilities.maxImageCount > 0
            && imageCount > capabilities.maxImageCount)
            imageCount = capabilities.maxImageCount;

        VkSwapchainCreateInfoKHR info = {};
        info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        info.surface = vkSurface;
        info.minImageCount = imageCount;
        info.imageFormat = format.format;
        info.imageColorSpace = format.colorSpace;
        info.imageExtent = extent;
        info.imageArrayLayers = 1;

        info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

        const auto canTransfer =
            (capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
            != 0;

        if (readableDrawable && canTransfer)
            info.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;

        info.preTransform = transform;
        info.compositeAlpha = chooseCompositeAlpha(capabilities, transparent);
        info.presentMode = choosePresentMode(physical);
        info.clipped = VK_TRUE;

        // The old handle is still ours to destroy afterwards.
        info.oldSwapchain = swapchain;

        auto created = VkSwapchainKHR {VK_NULL_HANDLE};

        if (vkCreateSwapchainKHR(vulkanDevice, &info, nullptr, &created)
            != VK_SUCCESS)
            return false;

        if (swapchain != VK_NULL_HANDLE)
            vkDestroySwapchainKHR(vulkanDevice, swapchain, nullptr);

        swapchain = created;
        swapchainFormat = format.format;
        swapchainReadable = readableDrawable && canTransfer;
        swapchainWidth = static_cast<int>(extent.width);
        swapchainHeight = static_cast<int>(extent.height);
        suboptimalIsExpected = transform == VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                               && isQuarterTurn(capabilities.supportedTransforms);

        return completeSwapchain(info, previousScale);
    }

    bool completeSwapchain(const VkSwapchainCreateInfoKHR& info, float previousScale)
    {
        logFirstSwapchain(info, appliedRenderScale);
        logRenderScaleChange(info, previousScale);

        const auto isReady =
            createImages() && createCompanions() && createSemaphores();

        if (isReady)
            notifyScaleChange();

        return isReady;
    }

    void logRenderScaleChange(const VkSwapchainCreateInfoKHR& info,
                              float previousScale) const
    {
        const auto isFirstSwapchain = info.oldSwapchain == VK_NULL_HANDLE;

        if (isFirstSwapchain || previousScale == appliedRenderScale)
            return;

        LOG("Vulkan: swapchain ",
            info.imageExtent.width,
            "x",
            info.imageExtent.height,
            " at render scale ",
            appliedRenderScale);
    }

    static void logFirstSwapchain(const VkSwapchainCreateInfoKHR& info, float scale)
    {
        static auto logged = false;

        if (logged)
            return;

        logged = true;
        const auto isMailbox = info.presentMode == VK_PRESENT_MODE_MAILBOX_KHR;

        LOG("Vulkan: swapchain ",
            info.imageExtent.width,
            "x",
            info.imageExtent.height,
            ", ",
            info.minImageCount,
            " images, format ",
            getVulkanFormatName(info.imageFormat),
            isMailbox ? ", mailbox" : ", FIFO",
            ", render scale ",
            scale);
    }

    bool createImages()
    {
        const auto vulkanDevice = getVulkanShared().getDevice();

        auto count = std::uint32_t {0};
        vkGetSwapchainImagesKHR(vulkanDevice, swapchain, &count, nullptr);

        auto handles = Vector<VkImage> {};
        handles.resize(static_cast<int>(count));
        vkGetSwapchainImagesKHR(vulkanDevice, swapchain, &count, handles.data());

        if (handles.empty())
            return false;

        for (auto handle: handles)
        {
            auto data = VulkanTextureData {};
            data.presentable = true;
            data.image = handle;
            data.format = swapchainFormat;
            data.width = swapchainWidth;
            data.height = swapchainHeight;
            data.attachmentView = makeVulkanImageView(vulkanDevice,
                                                      handle,
                                                      swapchainFormat,
                                                      VK_IMAGE_VIEW_TYPE_2D,
                                                      VK_IMAGE_ASPECT_COLOR_BIT,
                                                      1,
                                                      1);

            if (data.attachmentView == VK_NULL_HANDLE)
                return false;

            images.add(data);
        }

        return true;
    }

    bool createCompanions()
    {
        auto& gpu = Device::shared();
        auto& context = getVulkanContext(gpu);

        companions = {};
        companions.format = swapchainFormat;
        companions.width = swapchainWidth;
        companions.height = swapchainHeight;

        companions.sampleCount =
            sampleCount > 1 && gpu.supportsSampleCount(sampleCount) ? sampleCount
                                                                    : 1;

        if (companions.sampleCount > 1
            && !createVulkanMultisampleCompanion(context, companions))
            return false;

        if (depthEnabled || stencilEnabled)
            createVulkanDepthCompanion(context, companions, stencilEnabled, false);

        return true;
    }

    bool createSemaphores()
    {
        const auto vulkanDevice = getVulkanShared().getDevice();

        const auto maxSlots = std::max(images.size() - 1, 1);
        const auto slots = std::clamp(framesInFlight, 1, maxSlots);

        VkSemaphoreCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

        const auto makeSemaphores = [&](Vector<VkSemaphore>& into, int count)
        {
            for (auto index = 0; index < count; ++index)
            {
                auto semaphore = VkSemaphore {VK_NULL_HANDLE};

                if (vkCreateSemaphore(vulkanDevice, &info, nullptr, &semaphore)
                    != VK_SUCCESS)
                    return false;

                into.add(semaphore);
            }

            return true;
        };

        if (!makeSemaphores(acquireSemaphores, slots)
            || !makeSemaphores(renderFinished, images.size()))
            return false;

        slotValues.resize(slots, 0);
        currentSlot = 0;

        return true;
    }

    void destroySwapchainResources()
    {
        const auto vulkanDevice = getVulkanShared().getDevice();

        if (vulkanDevice == VK_NULL_HANDLE)
            return;

        waitForOutstandingWork();

        for (auto semaphore: acquireSemaphores)
            vkDestroySemaphore(vulkanDevice, semaphore, nullptr);

        for (auto semaphore: renderFinished)
            vkDestroySemaphore(vulkanDevice, semaphore, nullptr);

        acquireSemaphores.clear();
        renderFinished.clear();
        slotValues.clear();
        currentSlot = 0;

        for (auto& image: images)
            getVulkanShared().destroyImageView(image.attachmentView);

        images.clear();

        releaseVulkanCompanions(getVulkanContext(Device::shared()), companions);
        companions = {};
    }

    void destroySwapchain()
    {
        destroySwapchainResources();

        if (swapchain == VK_NULL_HANDLE)
            return;

        vkDestroySwapchainKHR(getVulkanShared().getDevice(), swapchain, nullptr);
        swapchain = VK_NULL_HANDLE;
    }

    void waitForOutstandingWork()
    {
        auto& shared = getVulkanShared();
        const auto vulkanDevice = shared.getDevice();

        if (vulkanDevice == VK_NULL_HANDLE)
            return;

        getVulkanContext(Device::shared()).waitIdle();

        auto lock = Threads::ScopedLock {shared.getQueueMutex()};
        vkDeviceWaitIdle(vulkanDevice);
    }

    bool rebuildSwapchain()
    {
        swapchainStale = false;
        companionsStale = false;

        destroySwapchainResources();

        if (createSwapchain())
            return true;

        destroySwapchain();
        swapchainStale = true;

        return false;
    }

    void rebuildCompanions()
    {
        companionsStale = false;

        if (swapchain == VK_NULL_HANDLE)
            return;

        waitForOutstandingWork();
        releaseVulkanCompanions(getVulkanContext(Device::shared()), companions);

        if (!createCompanions())
        {
            destroySwapchain();
            swapchainStale = true;
        }
    }

    // `companions` keeps ownership of the lent allocations.
    void lendCompanions(VulkanTextureData& target)
    {
        target.sampleCount = companions.sampleCount;

        target.msaaImage = companions.msaaImage;
        target.msaaView = companions.msaaView;
        target.msaaUse = companions.msaaUse;

        target.depthImage = companions.depthImage;
        target.depthAttachmentView = companions.depthAttachmentView;
        target.depthUse = companions.depthUse;
        target.depthHasStencil = companions.depthHasStencil;
        target.depthFormat = companions.depthFormat;
    }

    void reclaimCompanions(const VulkanTextureData& target)
    {
        companions.msaaUse = target.msaaUse;
        companions.depthUse = target.depthUse;
    }

    bool readyToRender()
    {
        if (deviceLost || !record.handle.isValid())
            return false;

        if (!Device::shared().isValid())
            return false;

        if (swapchainStale && !rebuildSwapchain())
            return false;

        if (companionsStale)
            rebuildCompanions();

        return swapchain != VK_NULL_HANDLE && !images.empty();
    }

    // Not re-entrant: a repaint() from inside view.render() is dropped.
    bool render()
    {
        return render([this](Frame& frame) { view.render(frame); });
    }

    bool render(const std::function<void(Frame&)>& draw)
    {
        if (rendering || !readyToRender())
            return false;

        rendering = true;
        const auto rendered = renderOneFrame(draw);
        rendering = false;

        if (rendered)
            repaintRetryDelay = firstRepaintRetryDelay;

        return rendered;
    }

    void repaintOnDemand()
    {
        if (render() || continuous || rendering || !readyToRender())
            return;

        retryRepaint();
    }

    void retryRepaint()
    {
        if (repaintRetryScheduled)
            return;

        repaintRetryScheduled = true;

        async.callAfter(repaintRetryDelay,
                        [this]
                        {
                            repaintRetryScheduled = false;
                            view.repaint();
                        });

        repaintRetryDelay =
            std::min(repaintRetryDelay * 2, longestRepaintRetryDelay);
    }

    bool renderOneFrame(const std::function<void(Frame&)>& draw)
    {
        auto& gpu = Device::shared();
        auto& context = getVulkanContext(gpu);
        const auto vulkanDevice = getVulkanShared().getDevice();

        context.waitFor(slotValues[currentSlot]);

        auto imageIndex = std::uint32_t {0};
        const auto acquired = vkAcquireNextImageKHR(vulkanDevice,
                                                    swapchain,
                                                    acquireTimeoutNanoseconds,
                                                    acquireSemaphores[currentSlot],
                                                    VK_NULL_HANDLE,
                                                    &imageIndex);

        if (acquired == VK_ERROR_DEVICE_LOST)
        {
            noteDeviceLost();
            return false;
        }

        if (acquired == VK_ERROR_OUT_OF_DATE_KHR)
        {
            swapchainStale = true;
            return false;
        }

        if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR)
            return false;

        if (acquired == VK_SUBOPTIMAL_KHR)
            noteSuboptimal();

        auto& target = images[static_cast<int>(imageIndex)];

        target.use = imageAcquired;
        lendCompanions(target);

        auto drawable = VulkanDrawable {};
        drawable.swapchain = swapchain;
        drawable.imageIndex = imageIndex;
        drawable.target = &target;
        drawable.acquired = acquireSemaphores[currentSlot];
        drawable.renderFinished = renderFinished[static_cast<int>(imageIndex)];
        drawable.readable = swapchainReadable;

        record.requestFrameCallback();

        {
            auto frame = Frame(gpu, &drawable, nullptr, nullptr, effectiveScale());
            draw(frame);
        }

        reclaimCompanions(target);

        slotValues[currentSlot] = context.lastSubmitted();
        currentSlot = (currentSlot + 1) % acquireSemaphores.size();

        handlePresentResult(drawable.presentResult);
        return true;
    }

    void handlePresentResult(VkResult result)
    {
        if (result == VK_ERROR_DEVICE_LOST)
        {
            noteDeviceLost();
            return;
        }

        if (result == VK_ERROR_OUT_OF_DATE_KHR)
            swapchainStale = true;

        if (result == VK_SUBOPTIMAL_KHR)
            noteSuboptimal();

        if (result == VK_NOT_READY)
            swapchainStale = true;
    }

    void noteSuboptimal()
    {
        if (!suboptimalIsExpected)
            swapchainStale = true;
    }

    void noteDeviceLost()
    {
        if (deviceLost)
            return;

        deviceLost = true;

        LOG("GPUView: the Vulkan device was lost; this view has stopped "
            "presenting. Rebuilding the device is not implemented on this "
            "backend, so onDeviceRestored will not fire.");

        stopContinuous();
        destroySwapchain();
        destroySurface();
    }

    GPUView& view;
    Graphics::ViewSurface& record;

    int sampleCount = 1;
    int maxFps = 0;
    int framesInFlight = 2;
    bool depthEnabled = false;
    bool readableDrawable = false;
    bool swapchainReadable = false;
    bool stencilEnabled = false;
    bool continuous = false;
    bool transparent = false;
    float requestedRenderScale = 1.f;

    // 1 where the surface could not take requestedRenderScale.
    float appliedRenderScale = 1.f;

    VkSurfaceKHR vkSurface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapchainFormat = VK_FORMAT_UNDEFINED;
    int swapchainWidth = 0;
    int swapchainHeight = 0;
    bool suboptimalIsExpected = false;

    Vector<VulkanTextureData> images;
    VulkanTextureData companions;

    Vector<VkSemaphore> acquireSemaphores;
    Vector<VkSemaphore> renderFinished;

    Vector<std::uint64_t> slotValues;
    int currentSlot = 0;

    bool swapchainStale = false;
    bool companionsStale = false;
    bool deviceLost = false;
    bool rendering = false;

    // Zero until the surface reports a scale.
    float backingScale = 0.f;

    Callback stampedTick = [] {};

    int skippedTickGeneration = 0;
    bool watchdogTickUnanswered = false;
    Time::MS repaintRetryDelay = firstRepaintRetryDelay;
    bool repaintRetryScheduled = false;
    Threads::AsyncScope async;

    Time::Instant lastTick;
    double accumulated = 0.0;
    bool pacingStarted = false;
};

GPUView::GPUView()
    : impl(*this)
{
}

GPUView::~GPUView() = default;

int GPUView::sampleCount() const
{
    return impl->sampleCount;
}

void GPUView::setSampleCount(int count)
{
    impl->sampleCount = count;
    impl->companionsStale = true;
}

void GPUView::setDepth(bool enabled)
{
    impl->depthEnabled = enabled;

    if (!enabled)
        impl->stencilEnabled = false;

    impl->companionsStale = true;
}

bool GPUView::hasDepth() const
{
    return impl->depthEnabled;
}

void GPUView::setStencil(bool enabled)
{
    impl->stencilEnabled = enabled;

    if (enabled)
        impl->depthEnabled = true;

    impl->companionsStale = true;
}

bool GPUView::hasStencil() const
{
    return impl->stencilEnabled;
}

void GPUView::setContinuous(bool continuous)
{
    if (impl->continuous == continuous)
        return;

    impl->continuous = continuous;

    if (continuous)
        impl->startContinuous();
    else
        impl->stopContinuous();
}

bool GPUView::isContinuous() const
{
    return impl->continuous;
}

void GPUView::setReadableDrawable(bool readable)
{
    if (impl->readableDrawable == readable)
        return;

    impl->readableDrawable = readable;
    impl->swapchainStale = true;
}

bool GPUView::hasReadableDrawable() const
{
    return impl->readableDrawable;
}

void GPUView::setMaxFps(int fps)
{
    impl->maxFps = fps;

    impl->pacingStarted = false;
}

int GPUView::maxFps() const
{
    return impl->maxFps;
}

void GPUView::setFramesInFlight(int count)
{
    impl->framesInFlight = count < 1 ? 1 : count;

    if (impl->swapchain != VK_NULL_HANDLE)
        impl->swapchainStale = true;
}

int GPUView::framesInFlight() const
{
    return impl->framesInFlight;
}

void GPUView::setTransparent(bool shouldBeTransparent)
{
    impl->transparent = shouldBeTransparent;

    if (impl->swapchain != VK_NULL_HANDLE)
        impl->swapchainStale = true;
}

bool GPUView::isTransparent() const
{
    return impl->transparent;
}

void GPUView::resizeStarted()
{
    impl->notifyScaleChange();
}

void GPUView::resizeFinished() {}

float GPUView::backingScale() const
{
    if (snapshotScale > 0.f)
        return snapshotScale;

    return impl->effectiveScale();
}

void GPUView::setRenderScale(float scale)
{
    const auto clamped = clampRenderScale(scale);

    if (clamped == impl->requestedRenderScale)
        return;

    impl->requestedRenderScale = clamped;

    if (impl->swapchain != VK_NULL_HANDLE)
        impl->swapchainStale = true;

    repaint();
}

float GPUView::renderScale() const
{
    return impl->requestedRenderScale;
}

void GPUView::paint(Graphics::Context&) {}

void GPUView::renderNow()
{
    impl->render();
}

bool GPUView::renderFrame(const std::function<void(Frame&)>& draw)
{
    return impl->render(draw);
}

// Needs no swapchain, so it also works headless.
Graphics::Image GPUView::renderNativeContent(float scale)
{
    const auto bounds = getLocalBounds();
    const auto pixelWidth = static_cast<int>(std::lround(bounds.w * scale));
    const auto pixelHeight = static_cast<int>(std::lround(bounds.h * scale));

    if (pixelWidth <= 0 || pixelHeight <= 0)
        return {};

    auto& device = Device::shared();

    if (!device.isValid())
        return {};

    auto descriptor = TextureDescriptor {};
    descriptor.width = pixelWidth;
    descriptor.height = pixelHeight;

    descriptor.format = TextureFormat::BGRA8Unorm;
    descriptor.renderTarget = true;

    descriptor.sampleCount =
        device.supportsSampleCount(impl->sampleCount) ? impl->sampleCount : 1;

    descriptor.depth = impl->depthEnabled;
    descriptor.stencil = impl->stencilEnabled;

    auto texture = device.makeTexture(descriptor);

    if (!texture.isValid())
        return {};

    {
        auto target = OffscreenTarget {};
        target.colorTexture = texture.nativeTexture();

        auto frame = Frame(device, target, scale);

        snapshotScale = scale;
        render(frame);
        snapshotScale = 0.f;
    }

    const auto pixelCount =
        static_cast<std::size_t>(pixelWidth) * static_cast<std::size_t>(pixelHeight);

    auto bgra = Vector<std::uint8_t>(static_cast<int>(pixelCount * 4));

    texture.read(bgra.data());

    const auto rowBytes = static_cast<std::size_t>(pixelWidth) * 4;

    return Graphics::imageFromPremultipliedBgra(
        bgra.data(), pixelWidth, pixelHeight, rowBytes);
}

bool GPUView::renderNativeContentToTarget(void*, float)
{
    return false;
}
} // namespace eacp::GPU
