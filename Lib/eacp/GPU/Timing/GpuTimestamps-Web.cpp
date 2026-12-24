#include "GpuTimestamps.h"
#include "TimestampQueries.h"

#include "../Device/Device.h"
#include "../WebGPU/WebGPUContext.h"

#include <emscripten/emscripten.h>

#include <memory>

// Copies the buffer's first `byteCount` bytes to `ticks`, unless mapping fails,
// and answers eacp_webgpu_ticks_answered on a later turn, never once the runtime
// has exited. Not wgpu::Buffer::MapAsync: a mapping pending at exit reaches the
// port's event manager after its destruction, and its answer aborts the page.
extern "C" void eacp_webgpu_map_ticks_later(WGPUBuffer buffer,
                                            int byteCount,
                                            std::uint64_t* ticks,
                                            void* state);

namespace eacp::GPU
{
namespace
{
constexpr auto passQueries = TimestampQueries::frameStart;
constexpr auto millisecondsPerNanosecond = 1.0 / 1'000'000.0;

constexpr std::uint64_t bytesOf(int queries)
{
    return static_cast<std::uint64_t>(queries) * sizeof(std::uint64_t);
}

wgpu::Buffer makeTimestampBuffer(const wgpu::Device& device, wgpu::BufferUsage usage)
{
    auto descriptor = wgpu::BufferDescriptor {};
    descriptor.size = bytesOf(passQueries);
    descriptor.usage = usage;
    return device.CreateBuffer(&descriptor);
}

// Kept alive by its mapping's callback, which can answer after the timer is gone.
struct TimestampReadback : std::enable_shared_from_this<TimestampReadback>
{
    void reset()
    {
        ticks.fill(0);
        complete = false;
    }

    void begin(int queries)
    {
        eacp_webgpu_map_ticks_later(
            buffer.Get(),
            static_cast<int>(bytesOf(queries)),
            ticks.data(),
            new std::shared_ptr<TimestampReadback>(shared_from_this()));
    }

    wgpu::Buffer buffer;
    Array<std::uint64_t, TimestampQueries::perSlot> ticks;
    bool complete = false;
};
} // namespace
} // namespace eacp::GPU

extern "C" EMSCRIPTEN_KEEPALIVE void eacp_webgpu_ticks_answered(void* state)
{
    using eacp::GPU::TimestampReadback;

    const auto readback = std::unique_ptr<std::shared_ptr<TimestampReadback>> {
        static_cast<std::shared_ptr<TimestampReadback>*>(state)};

    (*readback)->complete = true;
}

namespace eacp::GPU
{
struct GpuTimestamps::Native
{
    struct Slot
    {
        Slot() = default;

        ~Slot()
        {
            if (queries == nullptr)
                return;

            queries.Destroy();
            resolved.Destroy();
            readback->buffer.Destroy();
        }

        Slot(const Slot&) = delete;
        Slot& operator=(const Slot&) = delete;

        void create(const wgpu::Device& device)
        {
            auto descriptor = wgpu::QuerySetDescriptor {};
            descriptor.type = wgpu::QueryType::Timestamp;
            descriptor.count = static_cast<std::uint32_t>(passQueries);
            queries = device.CreateQuerySet(&descriptor);

            resolved = makeTimestampBuffer(device,
                                           wgpu::BufferUsage::QueryResolve
                                               | wgpu::BufferUsage::CopySrc);

            readback = std::make_shared<TimestampReadback>();
            readback->buffer = makeTimestampBuffer(
                device, wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst);
        }

        wgpu::QuerySet queries;
        wgpu::Buffer resolved;
        std::shared_ptr<TimestampReadback> readback;
        int usedQueries = 0;
    };

    Array<Slot, slotCount> slots;

    std::uint64_t previousFrameStart = 0;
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
    if (!impl->tried)
    {
        impl->tried = true;
        impl->supported =
            getWebGPUContext(device).hasFeature(wgpu::FeatureName::TimestampQuery);
    }

    if (!impl->supported)
        return;

    auto& entry = impl->slots[slot];

    if (entry.queries == nullptr)
        entry.create(getWebGPUContext(device).getDevice());

    entry.readback->reset();
}

void GpuTimestamps::beginRecording(int, void*) {}

void* GpuTimestamps::nativeSamples(int slot) const
{
    return impl->supported ? impl->slots[slot].queries.Get() : nullptr;
}

bool GpuTimestamps::endSlot(int slot, int passCount, void* nativeCommandBuffer)
{
    auto* recording = static_cast<WebGPURecording*>(nativeCommandBuffer);

    if (!impl->supported || recording == nullptr || recording->passOpen)
        return false;

    auto& entry = impl->slots[slot];
    entry.usedQueries = passCount * 2;

    if (entry.usedQueries == 0)
        return true;

    const auto& encoder = recording->encoder;

    encoder.ResolveQuerySet(entry.queries,
                            0,
                            static_cast<std::uint32_t>(entry.usedQueries),
                            entry.resolved,
                            0);
    encoder.CopyBufferToBuffer(
        entry.resolved, 0, entry.readback->buffer, 0, bytesOf(entry.usedQueries));

    return true;
}

void GpuTimestamps::noteSubmitted(int slot, std::uint64_t)
{
    if (!impl->supported)
        return;

    auto& entry = impl->slots[slot];

    if (entry.usedQueries == 0)
        entry.readback->complete = true;
    else
        entry.readback->begin(entry.usedQueries);
}

bool GpuTimestamps::isSlotComplete(int slot, const Device&) const
{
    const auto& readback = impl->slots[slot].readback;

    return readback != nullptr && readback->complete;
}

double GpuTimestamps::resolveSlot(int slot, int passCount, PassActivity* activity)
{
    if (!impl->supported || passCount == 0)
        return 0.0;

    auto& ticks = impl->slots[slot].readback->ticks;
    TimestampQueries::spanFrameOverPasses(
        ticks, passCount, impl->previousFrameStart);
    impl->previousFrameStart = ticks[TimestampQueries::frameStart];

    return TimestampQueries::resolve(
        ticks, passCount, millisecondsPerNanosecond, activity);
}
} // namespace eacp::GPU
