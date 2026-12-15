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
// The counter set holding GPUTimestamp. Looked up by name because counterSets
// is a list in no promised order, and a device may carry sets this knows
// nothing about.
id<MTLCounterSet> findTimestampSet(id<MTLDevice> device)
{
    for (id<MTLCounterSet> set in device.counterSets)
        if ([set.name isEqualToString:MTLCommonCounterSetTimestamp])
            return set;

    return nil;
}

// The first simultaneous CPU/GPU reading of the process, which every timer
// measures the clock rate from. Per process rather than per timer, because a
// CommandBuffer builds a timer of its own and reads it milliseconds later.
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

        // Retained so the slot can be asked whether the GPU has finished with
        // it, and so GPUStartTime/GPUEndTime survive to be read: the buffer is
        // autoreleased, and the pool it came from drains long before a frame
        // three frames later comes looking.
        ObjC::Ptr<NSObject<MTLCommandBuffer>> commandBuffer;
    };

    // Deferred rather than done in the constructor, because this is built by
    // Device, which is not yet itself when that runs - hence the Device
    // arriving with the first slot rather than at construction.
    void ensureCreated(GPU::Device& owner)
    {
        if (tried)
            return;

        tried = true;

        auto metal = (__bridge id<MTLDevice>) owner.nativeDevice();

        if (metal == nil)
            return;

        // Stage boundary is the only sampling point Apple silicon offers - not
        // draw, blit, dispatch or tile dispatch - which is the whole reason
        // timing here is per pass rather than a mark anywhere in the frame.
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

    // GPU ticks to milliseconds.
    //
    // sampleTimestamps hands back a simultaneous pair of readings, and both
    // sides of it are nanoseconds - not mach_absolute_time ticks, which on
    // Apple silicon are 41.667ns each and would put every duration out by that
    // factor. The pair is what says what a GPU tick is worth: one pair gives an
    // offset, two give the rate, so this keeps the process's first and takes
    // another now.
    //
    // On Apple silicon the two are the same clock and the ratio comes out at 1.
    // Deriving it anyway costs one call and is what makes this right on a
    // machine where they are not.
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

        // The two readings of a pair are not quite simultaneous, and in a
        // virtual machine the gap between them can reach a fraction of a
        // millisecond. Over a baseline of a few milliseconds that is a rate out
        // by several percent, so the clocks are taken as one until the
        // baseline is a second long and the gap no longer counts.
        constexpr auto shortestBaselineNanoseconds = 1e9;

        const auto scale = gpuElapsed > 0.0 && cpuElapsed > shortestBaselineNanoseconds
                               ? cpuElapsed / gpuElapsed
                               : 1.0;

        return scale * 1e-6;
    }

    // A pass's first and last samples bound it, and are the only two a compute
    // encoder writes. A boundary between them counts only if it lies inside
    // that pair: the slot's buffer is reused, so an unwritten sample still
    // holds a frame's worth of the past, which is always earlier than this
    // pass began. A sample the GPU never wrote comes back as the error value,
    // and a pass whose stages were dropped can end before it starts; either
    // way the pass has no activity rather than a negative one.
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

    // Unconditional, like endSlot's retain: a device with no counters still
    // times whole frames, so its slots still hold a command buffer.
    //
    // The previous frame's goes now rather than at the next endSlot: it is the
    // only thing the slot holds that is worth anything, and holding it is
    // holding that frame's drawable pool entry too.
    impl->slots[slot].commandBuffer.release();
}

void GpuTimestamps::beginRecording(int, void*)
{
    // Nothing to record. A Metal command buffer times itself, and the whole
    // frame's total comes off GPUStartTime/GPUEndTime once it has run.
}

void* GpuTimestamps::nativeSamples(int slot) const
{
    if (!impl->supported)
        return nullptr;

    return (__bridge void*) impl->slots[slot].samples.get();
}

// The command buffer is retained whether or not the counters exist, because it
// is what carries the frame's own GPU time - and because a slot the timer is
// waiting on cannot be answered without one.
bool GpuTimestamps::endSlot(int slot, int, void* nativeCommandBuffer)
{
    impl->slots[slot].commandBuffer.reset(
        (__bridge NSObject<MTLCommandBuffer>*) nativeCommandBuffer);

    return impl->slots[slot].commandBuffer.get() != nil;
}

void GpuTimestamps::noteSubmitted(int, std::uint64_t)
{
    // A D3D12 idea. Metal's command buffer knows its own status.
}

// The Device is a D3D12 need - its fence is what answers there. A Metal
// command buffer reports its own status, so the slot already holds the answer.
bool GpuTimestamps::isSlotComplete(int slot, const Device&) const
{
    auto buffer = (id<MTLCommandBuffer>) impl->slots[slot].commandBuffer.get();

    if (buffer == nil)
        return false;

    const auto status = buffer.status;

    // Error counts as finished: the frame failed, its timestamps are whatever
    // they are, and a slot left pending forever would stop every later frame
    // from being timed at all.
    return status == MTLCommandBufferStatusCompleted
           || status == MTLCommandBufferStatusError;
}

double GpuTimestamps::resolveSlot(int slot, int passCount, PassActivity* activity)
{
    auto& entry = impl->slots[slot];
    auto buffer = (id<MTLCommandBuffer>) entry.commandBuffer.get();
    auto samples = (id<MTLCounterSampleBuffer>) entry.samples.get();

    // A buffer that failed on the GPU has no times worth reading: either one
    // may be zero, and an end read against a start of zero is the time since
    // boot. The frame is reported unmeasured instead.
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

    // The frame's own total, which needs no counters at all - and so is the one
    // number that still works on a device that cannot sample them.
    if (buffer.GPUStartTime <= 0.0)
        return 0.0;

    const auto elapsed = buffer.GPUEndTime - buffer.GPUStartTime;

    return elapsed > 0.0 ? elapsed * 1000.0 : 0.0;
}
} // namespace eacp::GPU
