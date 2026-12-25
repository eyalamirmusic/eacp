#include <eacp/Core/Utils/WinInclude.h>

#include "GpuTimestamps.h"
#include "TimestampQueries.h"

#include "../Device/Device.h"
#include "../Windows/D3D12Types.h"

namespace eacp::GPU
{
namespace
{
constexpr UINT64 queryBytes = sizeof(UINT64);
} // namespace

struct GpuTimestamps::Native
{
    struct Slot
    {
        winrt::com_ptr<ID3D12QueryHeap> heap;
        winrt::com_ptr<ID3D12Resource> readback;

        const UINT64* mappedResults = nullptr;

        std::uint64_t fenceValue = 0;
        bool submitted = false;
    };

    ~Native()
    {
        if (owningContext == nullptr)
            return;

        for (auto& slot: slots)
        {
            owningContext->deferRelease(std::move(slot.heap));
            owningContext->deferRelease(std::move(slot.readback));
        }
    }

    void ensureCreated(GPU::Device& owner)
    {
        if (tried)
            return;

        tried = true;

        auto& context = getD3D12Context(owner);

        if (!context.isValid())
            return;

        owningContext = &context;
        auto* device = context.getDevice();

        D3D12_QUERY_HEAP_DESC heapDescriptor = {};
        heapDescriptor.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
        heapDescriptor.Count = static_cast<UINT>(TimestampQueries::perSlot);

        D3D12_HEAP_PROPERTIES heapProperties = {};
        heapProperties.Type = D3D12_HEAP_TYPE_READBACK;

        D3D12_RESOURCE_DESC bufferDescriptor = {};
        bufferDescriptor.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufferDescriptor.Width =
            queryBytes * static_cast<UINT64>(TimestampQueries::perSlot);
        bufferDescriptor.Height = 1;
        bufferDescriptor.DepthOrArraySize = 1;
        bufferDescriptor.MipLevels = 1;
        bufferDescriptor.Format = DXGI_FORMAT_UNKNOWN;
        bufferDescriptor.SampleDesc.Count = 1;
        bufferDescriptor.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        for (auto& slot: slots)
        {
            if (FAILED(device->CreateQueryHeap(&heapDescriptor,
                                               IID_PPV_ARGS(slot.heap.put()))))
                return;

            if (FAILED(device->CreateCommittedResource(
                    &heapProperties,
                    D3D12_HEAP_FLAG_NONE,
                    &bufferDescriptor,
                    D3D12_RESOURCE_STATE_COPY_DEST,
                    nullptr,
                    IID_PPV_ARGS(slot.readback.put()))))
                return;

            void* mapped = nullptr;

            if (FAILED(slot.readback->Map(0, nullptr, &mapped)))
                return;

            slot.mappedResults = static_cast<const UINT64*>(mapped);
        }

        if (auto* queue = context.getQueue())
            if (FAILED(queue->GetTimestampFrequency(&ticksPerSecond))
                || ticksPerSecond == 0)
                return;

        supported = ticksPerSecond != 0;
    }

    Array<Slot, slotCount> slots;

    D3D12Context* owningContext = nullptr;

    UINT64 ticksPerSecond = 0;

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

    if (!impl->supported)
        return;

    impl->slots[slot].submitted = false;
}

void GpuTimestamps::beginRecording(int slot, void* nativeCommandBuffer)
{
    if (!impl->supported)
        return;

    auto* list = static_cast<ID3D12GraphicsCommandList*>(nativeCommandBuffer);

    if (list == nullptr)
        return;

    list->EndQuery(impl->slots[slot].heap.get(),
                   D3D12_QUERY_TYPE_TIMESTAMP,
                   static_cast<UINT>(TimestampQueries::frameStart));
}

void* GpuTimestamps::nativeSamples(int slot) const
{
    if (!impl->supported)
        return nullptr;

    return impl->slots[slot].heap.get();
}

bool GpuTimestamps::endSlot(int slot, int passCount, void* nativeCommandBuffer)
{
    if (!impl->supported)
        return false;

    auto* list = static_cast<ID3D12GraphicsCommandList*>(nativeCommandBuffer);

    if (list == nullptr)
        return false;

    auto& entry = impl->slots[slot];

    list->EndQuery(entry.heap.get(),
                   D3D12_QUERY_TYPE_TIMESTAMP,
                   static_cast<UINT>(TimestampQueries::frameEnd));

    if (passCount > 0)
        list->ResolveQueryData(
            entry.heap.get(),
            D3D12_QUERY_TYPE_TIMESTAMP,
            0,
            static_cast<UINT>(TimestampQueries::passStart(passCount)),
            entry.readback.get(),
            0);

    list->ResolveQueryData(entry.heap.get(),
                           D3D12_QUERY_TYPE_TIMESTAMP,
                           static_cast<UINT>(TimestampQueries::frameStart),
                           2,
                           entry.readback.get(),
                           queryBytes
                               * static_cast<UINT64>(TimestampQueries::frameStart));

    return true;
}

void GpuTimestamps::noteSubmitted(int slot, std::uint64_t fenceValue)
{
    if (!impl->supported)
        return;

    impl->slots[slot].fenceValue = fenceValue;
    impl->slots[slot].submitted = true;
}

bool GpuTimestamps::isSlotComplete(int slot, const Device& device) const
{
    const auto& entry = impl->slots[slot];

    return entry.submitted && getD3D12Context(device).hasCompleted(entry.fenceValue);
}

double GpuTimestamps::resolveSlot(int slot, int passCount, PassActivity* activity)
{
    const auto& entry = impl->slots[slot];

    if (entry.mappedResults == nullptr || impl->ticksPerSecond == 0)
        return 0.0;

    const auto ticks =
        Span<const std::uint64_t> {entry.mappedResults, TimestampQueries::perSlot};

    if (TimestampQueries::wroteNone(ticks))
        impl->supported = false;

    const auto millisecondsPerTick =
        1000.0 / static_cast<double>(impl->ticksPerSecond);

    return TimestampQueries::resolve(
        ticks, passCount, millisecondsPerTick, activity);
}
} // namespace eacp::GPU
