#import <CoreVideo/CoreVideo.h>
#import <Metal/Metal.h>

#include "Device.h"

#include "../Frame/ComputePass.h"
#include "../Frame/RenderPass.h"
#include "../Pipeline/MetalFunctions-Apple.h"
#include "../Upscaling/MetalFX-Apple.h"

#include <eacp/Core/ObjC/CFRef.h>
#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/ObjC/Strings.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/Environment.h>

#include <algorithm>

namespace eacp::GPU
{
namespace
{
MTLSamplerMinMagFilter toMetalFilter(SamplerFilter filter)
{
    return filter == SamplerFilter::Nearest ? MTLSamplerMinMagFilterNearest
                                            : MTLSamplerMinMagFilterLinear;
}

MTLSamplerMipFilter toMetalMipFilter(SamplerMipFilter filter)
{
    switch (filter)
    {
        case SamplerMipFilter::None:
            return MTLSamplerMipFilterNotMipmapped;
        case SamplerMipFilter::Nearest:
            return MTLSamplerMipFilterNearest;
        case SamplerMipFilter::Linear:
            return MTLSamplerMipFilterLinear;
    }

    return MTLSamplerMipFilterNotMipmapped;
}

MTLSamplerAddressMode toMetalAddressMode(SamplerAddressMode mode)
{
    switch (mode)
    {
        case SamplerAddressMode::ClampToEdge:
            return MTLSamplerAddressModeClampToEdge;
        case SamplerAddressMode::Repeat:
            return MTLSamplerAddressModeRepeat;
        case SamplerAddressMode::MirrorRepeat:
            return MTLSamplerAddressModeMirrorRepeat;
        case SamplerAddressMode::ClampToBorder:
            return MTLSamplerAddressModeClampToBorderColor;
    }

    return MTLSamplerAddressModeClampToEdge;
}

MTLSamplerBorderColor toMetalBorderColor(SamplerBorderColor color)
{
    switch (color)
    {
        case SamplerBorderColor::TransparentBlack:
            return MTLSamplerBorderColorTransparentBlack;
        case SamplerBorderColor::OpaqueBlack:
            return MTLSamplerBorderColorOpaqueBlack;
        case SamplerBorderColor::OpaqueWhite:
            return MTLSamplerBorderColorOpaqueWhite;
    }

    return MTLSamplerBorderColorTransparentBlack;
}

ObjC::Ptr<NSObject<MTLSamplerState>>
    makeMetalSampler(id<MTLDevice> metalDevice, const SamplerDescriptor& descriptor)
{
    auto samplerDescriptor = ObjC::makePtr<MTLSamplerDescriptor>();
    auto* metal = samplerDescriptor.get();

    metal.minFilter = toMetalFilter(descriptor.minFilter);
    metal.magFilter = toMetalFilter(descriptor.magFilter);
    metal.mipFilter = toMetalMipFilter(descriptor.mipFilter);
    metal.sAddressMode = toMetalAddressMode(descriptor.addressU);
    metal.tAddressMode = toMetalAddressMode(descriptor.addressV);
    metal.rAddressMode = toMetalAddressMode(descriptor.addressW);
    metal.borderColor = toMetalBorderColor(descriptor.borderColor);
    metal.lodMinClamp = descriptor.lodMinClamp;
    metal.lodMaxClamp = descriptor.lodMaxClamp;

    if (descriptor.isFullyLinear())
        metal.maxAnisotropy =
            (NSUInteger) std::clamp(descriptor.maxAnisotropy, 1, 16);

    if (descriptor.compare)
        metal.compareFunction = Detail::toMetalCompareFunction(*descriptor.compare);

    return [metalDevice newSamplerStateWithDescriptor:metal];
}

bool isMac2Family(id<MTLDevice> metalDevice)
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    return [metalDevice supportsFamily:MTLGPUFamilyMac2] == YES;
#pragma clang diagnostic pop
}
} // namespace

struct Device::Native
{
    Native()
    {
        device = MTLCreateSystemDefaultDevice();

        if (device)
        {
            queue = [device.get() newCommandQueue];

            CVMetalTextureCacheRef cache = nullptr;
            CVMetalTextureCacheCreate(
                kCFAllocatorDefault, nullptr, device.get(), nullptr, &cache);
            textureCache.reset(cache);

            buildSamplers();
        }
    }

    void buildSamplers()
    {
        for (auto index = 0; index < samplingConfigurations; ++index)
            samplers[index] = makeMetalSampler(
                device.get(), SamplerDescriptor::from(samplingConfiguration(index)));
    }

    ObjC::Ptr<NSObject<MTLDevice>> device;
    ObjC::Ptr<NSObject<MTLCommandQueue>> queue;
    CFRef<CVMetalTextureCacheRef> textureCache;
    Array<ObjC::Ptr<NSObject<MTLSamplerState>>, samplingConfigurations> samplers;

    // Kept for the device's lifetime: a Sampler handle does not own its state.
    Vector<ObjC::Ptr<NSObject<MTLSamplerState>>> describedSamplers;

    ObjC::Ptr<NSObject<MTLCommandBuffer>> copyLastSubmitted() const
    {
        auto lock = Threads::ScopedLock {submissionMutex};
        return lastSubmitted;
    }

    // Retained: the command buffer is autoreleased.
    ObjC::Ptr<NSObject<MTLCommandBuffer>> lastSubmitted;
    mutable Threads::Mutex submissionMutex;
};

Device::Device()
    : impl()
{
}

Device& Device::shared()
{
    static Device instance;

    // Owned by the main thread whichever thread asked for it first.
    [[maybe_unused]] static const auto boundToMainThread =
        (instance.followMainThread(), true);

    return instance;
}

bool Device::isValid() const
{
    return impl->device.get() != nil;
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
        return "no Metal device";

    return Strings::toStdString([impl->device.get() name]);
}

bool Device::supportsSampleCount(int count) const
{
    if (count <= 1)
        return true;

    if (!isValid())
        return false;

    return [impl->device.get() supportsTextureSampleCount:(NSUInteger) count] == YES;
}

bool Device::supportsBlockCompression() const
{
    if (!isValid())
        return false;

    if (@available(macOS 11.0, iOS 16.4, *))
        return [impl->device.get() supportsBCTextureCompression] == YES;

    return false;
}

bool Device::supportsTextureFormat(TextureFormat format) const
{
    if (isCompressedFormat(format))
        return supportsBlockCompression();

    return isValid();
}

bool Device::supportsRenderTarget(TextureFormat format) const
{
    return isRenderableFormat(format) && supportsTextureFormat(format);
}

int Device::storageBufferOffsetAlignment() const
{
    return 4;
}

bool Device::supportsIndirectCount() const
{
    return false;
}

bool Device::supportsOcclusionQueries() const
{
    return isValid();
}

bool Device::supportsOcclusionSampleCounts() const
{
    return isValid();
}

int Device::maxTextureSlots() const
{
    return isValid() ? RenderPass::maxStageTextureSlots : 0;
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
    return false;
}

int Device::maxTextureLayers() const
{
    return isValid() ? 2048 : 0;
}

int Device::maxTextureSize3D() const
{
    return isValid() ? 2048 : 0;
}

bool Device::supportsCubeArrays() const
{
    auto metalDevice = (__bridge id<MTLDevice>) nativeDevice();

    if (metalDevice == nil)
        return false;

    return isMac2Family(metalDevice)
           || [metalDevice supportsFamily:MTLGPUFamilyApple4] == YES;
}

bool Device::supportsLayeredRendering() const
{
    auto metalDevice = (__bridge id<MTLDevice>) nativeDevice();

    if (metalDevice == nil)
        return false;

    return isMac2Family(metalDevice)
           || [metalDevice supportsFamily:MTLGPUFamilyApple5] == YES;
}

bool Device::supportsComputeWrite(TextureFormat format) const
{
    return isValid() && isRenderableFormat(format) && !isSrgbFormat(format)
           && format != TextureFormat::BGRA8Unorm;
}

namespace
{
bool readWritesAtTierOne(TextureFormat format)
{
    return format == TextureFormat::R32Float || format == TextureFormat::R32Uint
           || format == TextureFormat::R32Sint;
}

bool readWritesAtTierTwo(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::RGBA8Unorm:
        case TextureFormat::RGBA8Uint:
        case TextureFormat::RGBA8Sint:
        case TextureFormat::RGBA16Float:
        case TextureFormat::RGBA16Uint:
        case TextureFormat::RGBA16Sint:
        case TextureFormat::RGBA32Float:
        case TextureFormat::RGBA32Uint:
        case TextureFormat::RGBA32Sint:
        case TextureFormat::R16Float:
        case TextureFormat::R16Uint:
        case TextureFormat::R16Sint:
        case TextureFormat::R8Unorm:
        case TextureFormat::R8Uint:
        case TextureFormat::R8Sint:
            return true;
        default:
            return readWritesAtTierOne(format);
    }
}
} // namespace

bool Device::supportsShaderFloat16() const
{
    return isValid();
}

bool Device::supportsSampleRateShading() const
{
    return isValid();
}

bool Device::supportsComputeReadWrite(TextureFormat format) const
{
    auto metalDevice = (__bridge id<MTLDevice>) nativeDevice();

    if (metalDevice == nil || !supportsComputeWrite(format))
        return false;

    switch (metalDevice.readWriteTextureSupport)
    {
        case MTLReadWriteTextureTier2:
            return readWritesAtTierTwo(format);
        case MTLReadWriteTextureTier1:
            return readWritesAtTierOne(format);
        case MTLReadWriteTextureTierNone:
            break;
    }

    return false;
}

bool Device::supportsMipGeneration(TextureFormat format) const
{
    auto metalDevice = (__bridge id<MTLDevice>) nativeDevice();

    if (metalDevice == nil || !isRenderableFormat(format) || isIntegerFormat(format))
        return false;

    const auto fullFloat = format == TextureFormat::R32Float
                           || format == TextureFormat::RG32Float
                           || format == TextureFormat::RGBA32Float;

    return !fullFloat || metalDevice.supports32BitFloatFiltering;
}

int Device::maxComputeBufferSlots() const
{
    return isValid() ? ComputePass::maxBufferSlots : 0;
}

int Device::maxThreadgroupMemory() const
{
    auto metalDevice = (__bridge id<MTLDevice>) nativeDevice();

    if (metalDevice == nil)
        return 0;

    return (int) metalDevice.maxThreadgroupMemoryLength;
}

// EACP_NO_PACKED_SIMD_MATRIX answers no, here and in supportsBFloat16SimdMatrix.
bool Device::supportsHalfSimdMatrix() const
{
    if (!isValid() || getEnvFlag("EACP_NO_PACKED_SIMD_MATRIX"))
        return false;

    auto metalDevice = (__bridge id<MTLDevice>) nativeDevice();

    return [metalDevice supportsFamily:MTLGPUFamilyApple7] == YES;
}

bool Device::supportsBFloat16SimdMatrix() const
{
    if (!supportsHalfSimdMatrix())
        return false;

    if (@available(macOS 14.0, iOS 17.0, *))
        return true;

    return false;
}

bool Device::supportsRayQueries() const
{
    if (!isValid())
        return false;

    if (@available(macOS 12.0, iOS 15.0, *))
    {
        auto metalDevice = (__bridge id<MTLDevice>) nativeDevice();
        return metalDevice.supportsRaytracing == YES
               && metalDevice.supportsRaytracingFromRender == YES;
    }

    return false;
}

bool Device::supportsNativeUpscaling() const
{
    if (!isValid())
        return false;

#if EACP_HAS_METALFX
    if (@available(macOS 13.0, iOS 16.0, *))
    {
        auto descriptorClass = metalFXTemporalScalerDescriptorClass();
        auto metalDevice = (__bridge id<MTLDevice>) nativeDevice();
        return descriptorClass != nil
               && [descriptorClass supportsDevice:metalDevice] == YES;
    }
#endif

    return false;
}

bool Device::buildsHardwareRayQueries() const
{
    return true;
}

void* Device::nativeContext() const
{
    return nullptr;
}

void* Device::nativeDevice() const
{
    return (__bridge void*) impl->device.get();
}

void* Device::nativeQueue() const
{
    return (__bridge void*) impl->queue.get();
}

void* Device::nativeTextureCache() const
{
    return impl->textureCache.get();
}

void* Device::nativeSampler(TextureSampling sampling) const
{
    return (__bridge void*) impl->samplers[samplingIndex(sampling)].get();
}

void* Device::createNativeSampler(const SamplerDescriptor& descriptor)
{
    auto sampler = makeMetalSampler(impl->device.get(), descriptor);

    if (sampler.get() == nil)
        return nullptr;

    auto* native = (__bridge void*) sampler.get();
    impl->describedSamplers.add(std::move(sampler));
    return native;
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

void Device::trackSubmittedWork(void* nativeCommandBuffer)
{
    auto lock = Threads::ScopedLock {impl->submissionMutex};
    impl->lastSubmitted.reset(
        (__bridge NSObject<MTLCommandBuffer>*) nativeCommandBuffer);
}

void Device::waitForSubmittedWork()
{
    auto buffer = impl->copyLastSubmitted();

    if (buffer.get() != nil)
        [(id<MTLCommandBuffer>) buffer.get() waitUntilCompleted];
}

bool Device::hasUnfinishedWork() const
{
    auto buffer = impl->copyLastSubmitted();

    if (buffer.get() == nil)
        return false;

    auto status = [(id<MTLCommandBuffer>) buffer.get() status];
    return status != MTLCommandBufferStatusCompleted
           && status != MTLCommandBufferStatusError;
}
} // namespace eacp::GPU
