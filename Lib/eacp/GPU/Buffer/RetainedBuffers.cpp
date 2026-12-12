#include "RetainedBuffers.h"

#include "../Device/Device.h"

#include <algorithm>
#include <cstring>

namespace eacp::GPU
{
RetainedBuffers::RetainedBuffers(int elementSizeToUse, BufferUsage usageToUse)
    : elementSize(elementSizeToUse)
    , usage(usageToUse)
{
}

RetainedRun RetainedBuffers::add(const void* elements, int count)
{
    if (count <= 0)
        return {};

    auto run = takeRun(count);
    store(run.offset, static_cast<const std::byte*>(elements), count, true);
    return run;
}

int RetainedBuffers::write(int offset, const void* elements, int count)
{
    return store(offset, static_cast<const std::byte*>(elements), count, false);
}

void RetainedBuffers::release(const RetainedRun& run)
{
    if (run.isEmpty())
        return;

    if (blanksOnRelease())
        for (auto index = 0; index < run.count; ++index)
            store(run.offset + index, blank.data(), 1, false);

    freed[run.count].add(run.offset);
    freeCount += run.count;
}

void RetainedBuffers::setBlankOnRelease(bool shouldBlank, const void* blankElement)
{
    blank.clear();

    if (!shouldBlank)
        return;

    blank.resize(elementSize, std::byte {0});

    if (blankElement != nullptr)
        std::memcpy(blank.data(), blankElement, (std::size_t) elementSize);
}

void RetainedBuffers::clear()
{
    values.clear();
    written.clear();
    freed.clear();
    freeCount = 0;
    latestWrite = 0;
    ++epoch;
}

const Buffer* RetainedBuffers::sync()
{
    uploaded = 0;

    if (written.empty())
        return nullptr;

    auto frame = Device::shared().frameIndex();
    auto& slot = slots[(int) (frame % framesInFlight)];

    if (slot.frame != frame)
    {
        slot.frame = frame;
        slot.retired.clear();
    }

    if (slot.capacity < size())
        grow(slot, size());

    if (slot.epoch != epoch)
    {
        slot.epoch = epoch;
        slot.synced = 0;
    }

    auto& buffer = *slot.buffer;

    forEachRunWrittenSince(slot.synced,
                           [&](int offset, int count)
                           {
                               buffer.updateUnordered(elementAt(offset),
                                                      bytesOf(count),
                                                      bytesOf(offset));
                               uploaded += count;
                           });

    slot.synced = latestWrite;
    return &buffer;
}

std::int64_t RetainedBuffers::bytesOf(int count) const
{
    return (std::int64_t) elementSize * count;
}

std::byte* RetainedBuffers::elementAt(int index)
{
    return values.data() + bytesOf(index);
}

RetainedRun RetainedBuffers::takeRun(int count)
{
    if (auto found = freed.find(count);
        found != freed.end() && !found->second.empty())
    {
        auto offset = found->second.back();
        found->second.pop_back();
        freeCount -= count;
        return {offset, count};
    }

    return {size(), count};
}

int RetainedBuffers::store(int offset,
                           const std::byte* elements,
                           int count,
                           bool force)
{
    if (count <= 0 || offset < 0)
        return 0;

    if (offset + count > size())
    {
        values.resize((int) bytesOf(offset + count));
        written.resize(offset + count, 0);
        force = true;
    }

    auto stamp = latestWrite + 1;
    auto changed = 0;

    for (auto index = 0; index < count; ++index)
    {
        auto* target = elementAt(offset + index);
        const auto* source = elements + bytesOf(index);

        if (!force && std::memcmp(target, source, elementSize) == 0)
            continue;

        std::memcpy(target, source, elementSize);
        written[offset + index] = stamp;
        ++changed;
    }

    if (changed > 0)
        latestWrite = stamp;

    return changed;
}

// Half again what is needed, so a store growing a little each frame does not
// reallocate on each of them. The old buffer is kept until this slot comes
// round again: a draw earlier in this same frame may still read it.
void RetainedBuffers::grow(Slot& slot, int count)
{
    slot.capacity = std::max(count + count / 2, smallestCapacity);

    if (slot.buffer)
        slot.retired.push_back(std::move(slot.buffer));

    slot.buffer = std::make_unique<Buffer>(Device::shared(),
                                           nullptr,
                                           bytesOf(slot.capacity),
                                           usage,
                                           BufferStorage::Streaming);
    slot.synced = 0;
}
} // namespace eacp::GPU
