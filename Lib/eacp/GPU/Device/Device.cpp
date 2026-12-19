#include "Device.h"

#include "../Frame/Frame.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/ThreadUtils.h>
#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Graphics/Image/Image.h>

#include <cassert>
#include <typeindex>
#include <unordered_map>

namespace eacp::GPU
{
bool Device::rayQueryFallbackRequested()
{
    return getEnvFlag("EACP_RAY_QUERY_FALLBACK");
}

bool Device::usesRayQueryFallback() const
{
    return isValid()
           && (rayQueryFallbackForced || !supportsRayQueries()
               || !buildsHardwareRayQueries());
}

void Device::setRayQueryFallback(bool forced)
{
    rayQueryFallbackForced = forced;
}

bool Device::isRayQueryFallbackForced() const
{
    return rayQueryFallbackForced;
}

bool Device::upscalerFallbackRequested()
{
    return getEnvFlag("EACP_UPSCALER_FALLBACK");
}

bool Device::usesUpscalerFallback() const
{
    return isValid() && (upscalerFallbackForced || !supportsNativeUpscaling());
}

void Device::setUpscalerFallback(bool forced)
{
    upscalerFallbackForced = forced;
}

bool Device::isUpscalerFallbackForced() const
{
    return upscalerFallbackForced;
}

void Device::assertOwningThread() const
{
#ifndef NDEBUG
    const auto onOwningThread = mainThreadOwned
                                    ? Threads::isMainThread()
                                    : Threads::currentThreadId() == owningThread;

    assert(onOwningThread
           && "eacp: a GPU::Device and everything made from it belong to the "
              "thread that made it - give each thread its own");
#endif
}

Buffer Device::makeBuffer(const void* data,
                          std::int64_t bytes,
                          BufferUsage usage,
                          BufferStorage storage)
{
    assertOwningThread();

    return {*this, data, bytes, usage, storage};
}

Buffer Device::makeBuffer(std::int64_t bytes, BufferUsage usage)
{
    assertOwningThread();

    return {*this, nullptr, bytes, usage};
}

Buffer Device::makeBufferOverMemory(ExternalMemory memory, BufferUsage usage)
{
    assertOwningThread();

    return {*this, std::move(memory), usage};
}

Texture Device::makeTexture(const TextureDescriptor& descriptor, const void* pixels)
{
    return {*this, descriptor, pixels};
}

Texture Device::makeTextureFromSubresources(
    const TextureDescriptor& descriptor,
    std::span<const TextureSubresource> subresources)
{
    return {*this, descriptor, subresources};
}

Texture Device::wrapPixelBuffer(void* nativePixelBuffer)
{
    return {*this, nativePixelBuffer};
}

struct Device::SamplerCache
{
    Threads::Mutex mutex;
    std::unordered_map<SamplerDescriptor, Sampler, SamplerDescriptorHash> samplers;
};

std::shared_ptr<Device::SamplerCache> Device::makeSamplerCache()
{
    return std::make_shared<SamplerCache>();
}

Sampler Device::makeSampler(const SamplerDescriptor& descriptor)
{
    if (!isValid())
        return {};

    auto lock = Threads::ScopedLock(samplers->mutex);
    auto& cache = samplers->samplers;

    if (auto found = cache.find(descriptor); found != cache.end())
        return found->second;

    auto native = static_cast<void*>(nullptr);

    for (auto index = 0; index < samplingConfigurations; ++index)
        if (SamplerDescriptor::from(samplingConfiguration(index)) == descriptor)
            native = nativeSampler(samplingConfiguration(index));

    if (native == nullptr)
        native = createNativeSampler(descriptor);

    if (native == nullptr)
        return {};

    auto sampler = Sampler {native, descriptor};
    cache.emplace(descriptor, sampler);
    return sampler;
}

struct Device::PerDeviceObjects
{
    struct Entry
    {
        std::type_index type;
        std::shared_ptr<void> object;
    };

    ~PerDeviceObjects()
    {
        while (!entries.empty())
        {
            auto newest = std::move(entries.back().object);
            entries.pop_back();
        }
    }

    Threads::RecursiveMutex mutex;
    Vector<Entry> entries;
};

std::shared_ptr<Device::PerDeviceObjects> Device::makePerDeviceObjects()
{
    return std::make_shared<PerDeviceObjects>();
}

void* Device::findOrMakePerDevice(const std::type_info& type,
                                  std::shared_ptr<void> (*make)())
{
    auto lock = Threads::ScopedRecursiveLock(perDeviceObjects->mutex);
    auto& entries = perDeviceObjects->entries;

    for (auto& entry: entries)
        if (entry.type == type)
            return entry.object.get();

    auto object = make();
    entries.add(PerDeviceObjects::Entry {type, object});
    return object.get();
}

ShaderLibrary Device::makeShaderLibrary(const ShaderSource& source)
{
    return {*this, source};
}

RenderPipeline Device::makeRenderPipeline(const RenderPipelineDescriptor& descriptor)
{
    return {*this, descriptor};
}

ComputePipeline Device::makeComputePipeline(const ShaderLibrary& library)
{
    return {*this, library};
}

ComputePipeline Device::makeComputePipeline(const ShaderLibrary& library,
                                            const PipelineConstants& constants)
{
    return {*this, library, constants};
}

CommandBuffer Device::makeCommandBuffer()
{
    assertOwningThread();

    return CommandBuffer {*this};
}

const FrameTimings& Device::lastFrameTimings() const
{
    return timer.lastTimings();
}

std::uint64_t Device::frameIndex() const
{
    return frameCount;
}

bool Device::isFrameOpen() const
{
    return openFrame != nullptr;
}

FrameTimer& Device::frameTimer()
{
    return timer;
}

int Device::buffersCreated() const
{
    return bufferCount;
}

void Device::noteBufferCreated()
{
    ++bufferCount;
}

void Device::followMainThread()
{
    mainThreadOwned = true;
}

bool Device::supportsPassTimings() const
{
    return timer.isSupported();
}

Texture Device::makeTexture(const Graphics::Image& image)
{
    auto descriptor = TextureDescriptor {};
    descriptor.width = image.width();
    descriptor.height = image.height();
    descriptor.format = TextureFormat::RGBA8Unorm;

    return makeTexture(descriptor, image.pixels().data());
}

void Device::beginFrame()
{
    assertOwningThread();

    const auto isNestedFrame = openFrames > 1;

    if (isNestedFrame)
        return;

    ++frameCount;

    timer.beginFrame(frameCount, *this);
}

FrameNesting Device::enterFrame(Frame& frame)
{
    assertOwningThread();

    auto nesting = FrameNesting {openFrame};

    if (nesting.outer != nullptr)
    {
        nesting.outer->flush();
        nesting.timerSlot = timer.suspend();
    }

    openFrame = &frame;
    ++openFrames;

    return nesting;
}

void Device::leaveFrame(const FrameNesting& nesting)
{
    openFrame = nesting.outer;
    --openFrames;

    if (nesting.outer == nullptr)
        return;

    timer.resume(nesting.timerSlot);
    nesting.outer->resumeRecording();
}
} // namespace eacp::GPU
