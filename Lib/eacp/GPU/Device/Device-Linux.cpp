#include "Device.h"

#include "../Vulkan/VulkanContext.h"
#include "../Vulkan/VulkanTypes.h"

#include <eacp/Core/Utils/Singleton.h>

#include <algorithm>

namespace eacp::GPU
{
namespace
{
VkSamplerAddressMode toVkAddressMode(SamplerAddressMode mode)
{
    switch (mode)
    {
        case SamplerAddressMode::ClampToEdge:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case SamplerAddressMode::Repeat:
            return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        case SamplerAddressMode::MirrorRepeat:
            return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case SamplerAddressMode::ClampToBorder:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    }

    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
}

VkBorderColor toVkBorderColor(SamplerBorderColor color)
{
    switch (color)
    {
        case SamplerBorderColor::TransparentBlack:
            return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
        case SamplerBorderColor::OpaqueBlack:
            return VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
        case SamplerBorderColor::OpaqueWhite:
            return VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    }

    return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
}

VkFilter toVkFilter(SamplerFilter filter)
{
    return filter == SamplerFilter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
}

VkSamplerCreateInfo toVkSamplerInfo(const SamplerDescriptor& descriptor)
{
    constexpr auto levelZeroOnlyMaxLod = 0.25f;

    const auto& shared = getVulkanShared();
    const auto mipmapped = descriptor.mipFilter != SamplerMipFilter::None;
    const auto anisotropic = descriptor.maxAnisotropy > 1
                             && descriptor.isFullyLinear()
                             && shared.supportsSamplerAnisotropy();

    VkSamplerCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    info.magFilter = toVkFilter(descriptor.magFilter);
    info.minFilter = toVkFilter(descriptor.minFilter);
    info.mipmapMode = descriptor.mipFilter == SamplerMipFilter::Linear
                          ? VK_SAMPLER_MIPMAP_MODE_LINEAR
                          : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.addressModeU = toVkAddressMode(descriptor.addressU);
    info.addressModeV = toVkAddressMode(descriptor.addressV);
    info.addressModeW = toVkAddressMode(descriptor.addressW);
    info.anisotropyEnable = anisotropic ? VK_TRUE : VK_FALSE;
    info.maxAnisotropy =
        anisotropic ? std::min((float) descriptor.maxAnisotropy,
                               shared.getProperties().limits.maxSamplerAnisotropy)
                    : 1.f;
    info.compareEnable = descriptor.compare ? VK_TRUE : VK_FALSE;
    info.compareOp = descriptor.compare ? toVkCompareOp(*descriptor.compare)
                                        : VK_COMPARE_OP_NEVER;
    info.minLod = mipmapped ? descriptor.lodMinClamp : 0.f;
    info.maxLod = mipmapped ? std::min(descriptor.lodMaxClamp, VK_LOD_CLAMP_NONE)
                            : levelZeroOnlyMaxLod;
    info.borderColor = toVkBorderColor(descriptor.borderColor);
    return info;
}

struct OwnedSamplers
{
    ~OwnedSamplers()
    {
        const auto device = getVulkanShared().getDevice();

        if (device == VK_NULL_HANDLE)
            return;

        for (auto sampler: samplers)
            vkDestroySampler(device, sampler, nullptr);
    }

    Vector<VkSampler> samplers;
};
} // namespace

struct Device::Native
{
    // Destroyed after the context, which waits for the GPU to go idle.
    OwnedSamplers samplers;

    mutable VulkanContext context;
};

Device::Device()
    : impl()
{
}

Device& Device::shared()
{
    // Never destroyed: GPU views may release resources on it after main returns.
    static auto& instance = Singleton::getImmortal<Device>();

    // Belongs to the main thread whichever thread asked for it first.
    [[maybe_unused]] static const auto boundToMainThread =
        (instance.followMainThread(),
         instance.impl->context.followMainThread(),
         true);

    return instance;
}

VulkanContext& getVulkanContext(const Device& device)
{
    return *static_cast<VulkanContext*>(device.nativeContext());
}

bool Device::isValid() const
{
    return impl->context.isValid();
}

bool Device::supportsReadback() const
{
    return isValid();
}

std::uint64_t Device::backendGeneration() const
{
    return 0;
}

std::string Device::name() const
{
    if (!isValid())
        return "no Vulkan device";

    return getVulkanShared().getAdapterName();
}

bool Device::supportsSampleCount(int count) const
{
    if (count <= 1)
        return true;

    if (!isValid() || count > 64 || (count & (count - 1)) != 0)
        return false;

    const auto& limits = getVulkanShared().getProperties().limits;
    const auto bit = static_cast<VkSampleCountFlags>(count);

    return (limits.framebufferColorSampleCounts & bit) != 0
           && (limits.framebufferDepthSampleCounts & bit) != 0
           && (limits.sampledImageColorSampleCounts & bit) != 0;
}

bool Device::supportsBlockCompression() const
{
    return isValid()
           && getVulkanShared().getFeatures().textureCompressionBC == VK_TRUE;
}

int Device::storageBufferOffsetAlignment() const
{
    if (!isValid())
        return 4;

    const auto alignment =
        getVulkanShared().getProperties().limits.minStorageBufferOffsetAlignment;

    return alignment > 0 ? (int) alignment : 4;
}

bool Device::supportsIndirectCount() const
{
    return isValid() && getVulkanShared().supportsIndirectCount();
}

bool Device::supportsOcclusionQueries() const
{
    return isValid();
}

bool Device::supportsOcclusionSampleCounts() const
{
    return isValid() && getVulkanShared().supportsPreciseOcclusionQueries();
}

bool Device::supportsRayQueries() const
{
    return isValid() && getVulkanShared().supportsRayQueries();
}

bool Device::supportsNativeUpscaling() const
{
    return false;
}

bool Device::buildsHardwareRayQueries() const
{
    return true;
}

int Device::maxTextureSlots() const
{
    return isValid() ? vulkanTextureSlots() : 0;
}

int Device::maxSamplerSlots() const
{
    return maxTextureSlots();
}

bool Device::supportsVertexTextures() const
{
    return isValid();
}

bool Device::stagesShareTextureSlots() const
{
    return true;
}

int Device::maxComputeBufferSlots() const
{
    return isValid() ? vulkanComputeBufferSlots() : 0;
}

int Device::maxTextureLayers() const
{
    if (!isValid())
        return 0;

    return (int) getVulkanShared().getProperties().limits.maxImageArrayLayers;
}

int Device::maxTextureSize3D() const
{
    if (!isValid())
        return 0;

    return (int) getVulkanShared().getProperties().limits.maxImageDimension3D;
}

bool Device::supportsCubeArrays() const
{
    return isValid() && getVulkanShared().getFeatures().imageCubeArray == VK_TRUE;
}

bool Device::supportsLayeredRendering() const
{
    return isValid() && getVulkanShared().supportsLayeredRendering();
}

bool Device::supportsComputeWrite(TextureFormat format) const
{
    if (!isValid() || !isRenderableFormat(format) || isSrgbFormat(format)
        || format == TextureFormat::BGRA8Unorm)
        return false;

    VkFormatProperties properties = {};
    vkGetPhysicalDeviceFormatProperties(
        getVulkanShared().getPhysicalDevice(), toVkFormat(format), &properties);

    return (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)
           != 0;
}

namespace
{
bool hasOptimalTilingFeature(TextureFormat format, VkFormatFeatureFlags feature)
{
    VkFormatProperties properties = {};
    vkGetPhysicalDeviceFormatProperties(
        getVulkanShared().getPhysicalDevice(), toVkFormat(format), &properties);

    return (properties.optimalTilingFeatures & feature) == feature;
}
} // namespace

bool Device::supportsTextureFormat(TextureFormat format) const
{
    return isValid()
           && hasOptimalTilingFeature(format, VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);
}

bool Device::supportsRenderTarget(TextureFormat format) const
{
    return isValid() && isRenderableFormat(format)
           && hasOptimalTilingFeature(format,
                                      VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT);
}

namespace
{
bool isBaseStorageImageFormat(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::RGBA8Unorm:
        case TextureFormat::RGBA16Float:
        case TextureFormat::RGBA32Float:
        case TextureFormat::R32Float:
        case TextureFormat::RGBA8Uint:
        case TextureFormat::RGBA16Uint:
        case TextureFormat::RGBA32Uint:
        case TextureFormat::R32Uint:
        case TextureFormat::RGBA8Sint:
        case TextureFormat::RGBA16Sint:
        case TextureFormat::RGBA32Sint:
        case TextureFormat::R32Sint:
            return true;
        default:
            return false;
    }
}
} // namespace

bool Device::supportsShaderFloat16() const
{
    return isValid() && getVulkanShared().supportsShaderFloat16();
}

bool Device::supportsSampleRateShading() const
{
    return isValid() && getVulkanShared().supportsSampleRateShading();
}

bool Device::supportsComputeReadWrite(TextureFormat format) const
{
    if (!supportsComputeWrite(format))
        return false;

    return isBaseStorageImageFormat(format)
           || getVulkanShared().getFeatures().shaderStorageImageExtendedFormats
                  == VK_TRUE;
}

bool Device::supportsMipGeneration(TextureFormat format) const
{
    if (!isValid() || !isRenderableFormat(format) || isIntegerFormat(format))
        return false;

    VkFormatProperties properties = {};
    vkGetPhysicalDeviceFormatProperties(
        getVulkanShared().getPhysicalDevice(), toVkFormat(format), &properties);

    constexpr auto needed = VkFormatFeatureFlags {
        VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT
        | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT};

    return (properties.optimalTilingFeatures & needed) == needed;
}

int Device::maxThreadgroupMemory() const
{
    if (!isValid())
        return 0;

    return (int) getVulkanShared().getProperties().limits.maxComputeSharedMemorySize;
}

bool Device::supportsHalfSimdMatrix() const
{
    return false;
}

bool Device::supportsBFloat16SimdMatrix() const
{
    return false;
}

void* Device::nativeContext() const
{
    return &impl->context;
}

void* Device::nativeDevice() const
{
    return getVulkanShared().getDevice();
}

void* Device::nativeQueue() const
{
    return getVulkanShared().getQueue();
}

void* Device::nativeTextureCache() const
{
    return nullptr;
}

void* Device::nativeSampler(TextureSampling sampling) const
{
    if (!isValid())
        return nullptr;

    return getVulkanShared().getSampler(sampling);
}

void* Device::createNativeSampler(const SamplerDescriptor& descriptor)
{
    const auto info = toVkSamplerInfo(descriptor);
    auto sampler = VkSampler {VK_NULL_HANDLE};

    if (vkCreateSampler(getVulkanShared().getDevice(), &info, nullptr, &sampler)
        != VK_SUCCESS)
        return nullptr;

    impl->samplers.samplers.add(sampler);
    return reinterpret_cast<void*>(sampler);
}

bool Device::supportsPerBindSamplers() const
{
    return isValid();
}

bool Device::supportsClampToBorder() const
{
    return isValid();
}

bool Device::supportsMultisampledSampleableDepth() const
{
    return isValid();
}

void Device::trackSubmittedWork(void*) {}

bool Device::hasUnfinishedWork() const
{
    return false;
}

void Device::waitForSubmittedWork()
{
    impl->context.waitIdle();
}
} // namespace eacp::GPU
