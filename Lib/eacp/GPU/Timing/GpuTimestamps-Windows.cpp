#include <eacp/Core/Utils/WinInclude.h>

#include "GpuTimestamps.h"
#include "PassShares.h"

#include "../Device/Device.h"
#include "../Windows/D3D12Types.h"

namespace eacp::GPU
{
namespace
{
constexpr int frameStartQuery = GpuTimestamps::maxTimedPasses * 2;
constexpr int frameEndQuery = frameStartQuery + 1;
constexpr int queriesPerSlot = frameEndQuery + 1;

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

    void ensureCreated(GPU::Device& owner)
    {
        if (tried)
            return;

        tried = true;

        auto& context = getD3D12Context(owner);

        if (!context.isValid())
            return;

        auto* device = context.getDevice();

        D3D12_QUERY_HEAP_DESC heapDescriptor = {};
        heapDescriptor.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
        heapDescriptor.Count = static_cast<UINT>(queriesPerSlot);

        D3D12_HEAP_PROPERTIES heapProperties = {};
        heapProperties.Type = D3D12_HEAP_TYPE_READBACK;

        D3D12_RESOURCE_DESC bufferDescriptor = {};
        bufferDescriptor.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufferDescriptor.Width = queryBytes * static_cast<UINT64>(queriesPerSlot);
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
                   static_cast<UINT>(frameStartQuery));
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
                   static_cast<UINT>(frameEndQuery));

    if (passCount > 0)
        list->ResolveQueryData(entry.heap.get(),
                               D3D12_QUERY_TYPE_TIMESTAMP,
                               0,
                               static_cast<UINT>(passCount * 2),
                               entry.readback.get(),
                               0);

    list->ResolveQueryData(entry.heap.get(),
                           D3D12_QUERY_TYPE_TIMESTAMP,
                           static_cast<UINT>(frameStartQuery),
                           2,
                           entry.readback.get(),
                           queryBytes * static_cast<UINT64>(frameStartQuery));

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

    const auto toMilliseconds = [this](UINT64 start, UINT64 end)
    {
        if (end <= start)
            return 0.0;

        return (double) (end - start) * 1000.0 / (double) impl->ticksPerSecond;
    };

    const auto frameStart = entry.mappedResults[frameStartQuery];
    const auto frameEnd = entry.mappedResults[frameEndQuery];

    for (auto pass = 0; pass < passCount; ++pass)
    {
        const auto start = entry.mappedResults[pass * 2];
        const auto end = entry.mappedResults[pass * 2 + 1];

        if (start != 0 && end > start)
            activity[pass].add(toMilliseconds(frameStart, start),
                               toMilliseconds(frameStart, end));
    }

    const auto adapterNeverWroteTimestamps = frameStart == 0 && frameEnd == 0;

    if (adapterNeverWroteTimestamps)
        impl->supported = false;

    return toMilliseconds(frameStart, frameEnd);
}
} // namespace eacp::GPU
