#import <Metal/Metal.h>

#include "GpuTimestamps.h"
#include "PassSamples-Apple.h"
#include "PassShares.h"

#include "../Device/Device.h"

#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/Utils/Containers.h>

#include <cstdint>

namespace eacp::GPU
{
namespace
{
id<MTLCounterSet> findTimestampSet(id<MTLDevice> device)
{
    for (id<MTLCounterSet> set in device.counterSets)
        if ([set.name isEqualToString:MTLCommonCounterSetTimestamp])
            return set;

    return nil;
}

struct ClockBaseline
{
    explicit ClockBaseline(id<MTLDevice> metal)
    {
        [metal sampleTimestamps:&cpu gpuTimestamp:&gpu];
    }

    MTLTimestamp cpu = 0;
    MTLTimestamp gpu = 0;
};

const ClockBaseline& clockBaseline(id<MTLDevice> metal)
{
    static const auto baseline = ClockBaseline {metal};
    return baseline;
}

} // namespace

struct GpuTimestamps::Native
{
    struct Slot
    {
        ObjC::Ptr<NSObject<MTLCounterSampleBuffer>> samples;

        // Retained: the command buffer arrives autoreleased.
        ObjC::Ptr<NSObject<MTLCommandBuffer>> commandBuffer;
    };

    void ensureCreated(GPU::Device& owner)
    {
        if (tried)
            return;

        tried = true;

        auto metal = (__bridge id<MTLDevice>) owner.nativeDevice();

        if (metal == nil)
            return;

        if (![metal supportsCounterSampling:MTLCounterSamplingPointAtStageBoundary])
            return;

        auto set = findTimestampSet(metal);

        if (set == nil)
            return;

        auto descriptor = ObjC::makePtr<MTLCounterSampleBufferDescriptor>();
        descriptor.get().counterSet = set;
        descriptor.get().storageMode = MTLStorageModeShared;
        descriptor.get().sampleCount =
            (NSUInteger) (maxTimedPasses * PassSamples::perPass);

        for (auto& slot : slots)
        {
            NSError* error = nil;
            auto buffer = [metal newCounterSampleBufferWithDescriptor:descriptor.get()
                                                                error:&error];

            if (buffer == nil)
                return;

            slot.samples.set((NSObject<MTLCounterSampleBuffer>*) buffer);
        }

        clockBaseline(metal);

        supported = true;
    }

    double ticksToMilliseconds() const
    {
        auto metal = (__bridge id<MTLDevice>) Device::shared().nativeDevice();

        if (metal == nil)
            return 0.0;

        const auto& first = clockBaseline(metal);

        MTLTimestamp cpu = 0;
        MTLTimestamp gpu = 0;
        [metal sampleTimestamps:&cpu gpuTimestamp:&gpu];

        const auto cpuElapsed = (double) (cpu - first.cpu);
        const auto gpuElapsed = (double) (gpu - first.gpu);

        constexpr auto shortestBaselineNanoseconds = 1e9;

        const auto scale = gpuElapsed > 0.0 && cpuElapsed > shortestBaselineNanoseconds
                               ? cpuElapsed / gpuElapsed
                               : 1.0;

        return scale * 1e-6;
    }

    void readActivity(const MTLCounterResultTimestamp* results,
                      int passCount,
                      PassActivity* activity) const
    {
        const auto sample = [results](int pass, int boundary)
        { return results[PassSamples::index(pass, boundary)].timestamp; };

        const auto isWritten = [](MTLTimestamp value)
        { return value != MTLCounterErrorValue && value != 0; };

        auto origin = MTLCounterErrorValue;

        for (auto pass = 0; pass < passCount; ++pass)
            if (const auto start = sample(pass, PassSamples::vertexStart);
                isWritten(start) && start < origin)
                origin = start;

        const auto scale = ticksToMilliseconds();
        const auto at = [origin, scale](MTLTimestamp value)
        { return (double) (std::int64_t) (value - origin) * scale; };

        for (auto pass = 0; pass < passCount; ++pass)
        {
            const auto start = sample(pass, PassSamples::vertexStart);
            const auto end = sample(pass, PassSamples::fragmentEnd);

            if (!isWritten(start) || !isWritten(end) || end < start)
                continue;

            const auto vertexEnd = sample(pass, PassSamples::vertexEnd);
            const auto fragmentStart = sample(pass, PassSamples::fragmentStart);

            const auto isInside = [start, end](MTLTimestamp value)
            { return value >= start && value <= end; };

            if (isInside(vertexEnd) && isInside(fragmentStart))
            {
                activity[pass].add(at(start), at(vertexEnd));
                activity[pass].add(at(fragmentStart), at(end));
            }
            else
                activity[pass].add(at(start), at(end));
        }
    }

    Array<Slot, slotCount> slots;

    bool supported = false;
    bool tried = false;
};

GpuTimestamps::GpuTimestamps() = default;
GpuTimestamps::~GpuTimestamps() = default;

bool GpuTimestamps::isSupported() const
{
    return impl->supported;
}

void GpuTimestamps::beginSlot(int slot, Device& device)
{
    impl->ensureCreated(device);

    impl->slots[slot].commandBuffer.release();
}

void GpuTimestamps::beginRecording(int, void*) {}

void* GpuTimestamps::nativeSamples(int slot) const
{
    if (!impl->supported)
        return nullptr;

    return (__bridge void*) impl->slots[slot].samples.get();
}

bool GpuTimestamps::endSlot(int slot, int, void* nativeCommandBuffer)
{
    impl->slots[slot].commandBuffer.reset(
        (__bridge NSObject<MTLCommandBuffer>*) nativeCommandBuffer);

    return impl->slots[slot].commandBuffer.get() != nil;
}

void GpuTimestamps::noteSubmitted(int, std::uint64_t) {}

bool GpuTimestamps::isSlotComplete(int slot, const Device&) const
{
    auto buffer = (id<MTLCommandBuffer>) impl->slots[slot].commandBuffer.get();

    if (buffer == nil)
        return false;

    const auto status = buffer.status;

    return status == MTLCommandBufferStatusCompleted
           || status == MTLCommandBufferStatusError;
}

double GpuTimestamps::resolveSlot(int slot, int passCount, PassActivity* activity)
{
    auto& entry = impl->slots[slot];
    auto buffer = (id<MTLCommandBuffer>) entry.commandBuffer.get();
    auto samples = (id<MTLCounterSampleBuffer>) entry.samples.get();

    if (buffer == nil || buffer.status != MTLCommandBufferStatusCompleted)
        return 0.0;

    if (samples != nil && passCount > 0)
    {
        const auto count = (NSUInteger) (passCount * PassSamples::perPass);
        auto data = [samples resolveCounterRange:NSMakeRange(0, count)];

        if (data != nil && data.length >= count * sizeof(MTLCounterResultTimestamp))
            impl->readActivity(
                (const MTLCounterResultTimestamp*) data.bytes, passCount, activity);
    }

    if (buffer.GPUStartTime <= 0.0)
        return 0.0;

    const auto elapsed = buffer.GPUEndTime - buffer.GPUStartTime;

    return elapsed > 0.0 ? elapsed * 1000.0 : 0.0;
}
} // namespace eacp::GPU
