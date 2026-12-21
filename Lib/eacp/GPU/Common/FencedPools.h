#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace eacp::GPU::FencedPools
{
template <typename T>
concept Timeline = requires(const T& timeline, std::uint64_t value) {
    { timeline.hasCompleted(value) } -> std::convertible_to<bool>;
};

// Lendable again once the timeline passes `freeAt`.
template <typename Buffer>
struct Slot
{
    Buffer buffer {};
    std::size_t bytes = 0;
    std::uint64_t freeAt = 0;
    bool lent = false;
};

// A page of the constant ring: mapped for its whole life and bump-allocated
// from, `used` bytes at a time, by the one recording holding it.
template <typename Buffer>
struct Page
{
    Buffer buffer {};
    std::size_t bytes = 0;
    std::size_t used = 0;
    std::uint64_t freeAt = 0;
    bool lent = false;

    std::size_t remaining() const { return bytes - used; }
};

template <typename Lendable>
bool isFree(const Lendable& item, const Timeline auto& timeline)
{
    return !item.lent && timeline.hasCompleted(item.freeAt);
}

// `make` is `bool(Buffer&, std::size_t)`; a regrown slot's old buffer goes to
// `retire`. Null when a buffer cannot be made.
template <typename Buffer, typename MakeBuffer, typename RetireBuffer>
Slot<Buffer>* acquireSlot(Vector<Slot<Buffer>>& slots,
                          Vector<int>& taken,
                          std::size_t bytes,
                          const Timeline auto& timeline,
                          MakeBuffer&& make,
                          RetireBuffer&& retire)
{
    for (auto index = 0; index < slots.size(); ++index)
    {
        auto& slot = slots[index];

        if (isFree(slot, timeline) && slot.bytes >= bytes)
        {
            slot.lent = true;
            taken.add(index);
            return &slot;
        }
    }

    for (auto index = 0; index < slots.size(); ++index)
    {
        auto& slot = slots[index];

        if (!isFree(slot, timeline))
            continue;

        auto grown = Buffer {};

        if (!make(grown, bytes))
            return nullptr;

        retire(slot.buffer);
        slot.buffer = std::move(grown);
        slot.bytes = bytes;
        slot.lent = true;
        taken.add(index);
        return &slot;
    }

    auto slot = Slot<Buffer> {};

    if (!make(slot.buffer, bytes))
        return nullptr;

    slot.bytes = bytes;
    slot.lent = true;

    auto& added = slots.add(std::move(slot));
    taken.add(slots.size() - 1);
    return &added;
}

// `make` is `bool(Buffer&, std::size_t)`. Null when a buffer cannot be made.
template <typename Buffer, typename MakeBuffer>
Page<Buffer>* takePage(Vector<Page<Buffer>>& pages,
                       Vector<int>& taken,
                       std::size_t bytes,
                       std::size_t pageBytes,
                       const Timeline auto& timeline,
                       MakeBuffer&& make)
{
    if (!taken.empty())
    {
        auto& open = pages[taken[taken.getLastElementIndex()]];

        if (open.remaining() >= bytes)
            return &open;
    }

    auto take = [&](int index)
    {
        auto& page = pages[index];
        page.lent = true;
        page.used = 0;
        taken.add(index);
        return &page;
    };

    for (auto index = 0; index < pages.size(); ++index)
    {
        const auto& page = pages[index];

        if (isFree(page, timeline) && page.bytes >= bytes)
            return take(index);
    }

    auto page = Page<Buffer> {};
    page.bytes = std::max(pageBytes, bytes);

    if (!make(page.buffer, page.bytes))
        return nullptr;

    pages.add(std::move(page));
    return take(pages.size() - 1);
}

// `freeAt` is 0 for a recording that never reached the GPU.
template <typename Lendable>
void giveBack(Vector<Lendable>& items, Vector<int>& taken, std::uint64_t freeAt)
{
    for (auto index: taken)
    {
        if (index < 0 || index >= items.size())
            continue;

        items[index].lent = false;
        items[index].freeAt = freeAt;
    }

    taken.clear();
}

// `make` is `bool(Chunk&)`, capacity already set. Null on failure.
template <typename Chunk, typename MakeChunk>
Chunk* roomFor(Vector<Chunk>& chunks,
               int& cursor,
               std::size_t bytes,
               std::size_t chunkBytes,
               MakeChunk&& make)
{
    while (cursor < chunks.size())
    {
        auto& chunk = chunks[cursor];

        if (chunk.capacity - chunk.used >= bytes)
            return &chunk;

        ++cursor;
    }

    auto chunk = Chunk {};
    chunk.capacity = std::max(chunkBytes, bytes);

    if (!make(chunk))
        return nullptr;

    return &chunks.add(std::move(chunk));
}

// Only once the recording's value has passed.
template <typename Chunk>
void rewind(Vector<Chunk>& chunks, int& cursor)
{
    for (auto& chunk: chunks)
        chunk.used = 0;

    cursor = 0;
}

// Items the GPU may still read, held until the submission they were retired
// during has completed. Owner thread only.
template <typename T>
class DeferredRelease
{
public:
    void retire(T item) { entries.add({std::move(item)}); }

    // Call once nothing is recording, with the last submitted value.
    void stamp(std::uint64_t lastSubmittedValue)
    {
        for (auto& entry: entries)
        {
            if (!entry.stamped)
            {
                entry.fenceValue = lastSubmittedValue;
                entry.stamped = true;
            }
        }
    }

    // `release` is `void(T&)`, called in retire order.
    template <typename Release>
    void releaseCompleted(const Timeline auto& timeline, Release&& release)
    {
        entries.eraseIf(
            [&](Entry& entry)
            {
                if (!entry.stamped || !timeline.hasCompleted(entry.fenceValue))
                    return false;

                release(entry.item);
                return true;
            });
    }

    // Only once the GPU is idle.
    template <typename Release>
    void releaseAll(Release&& release)
    {
        for (auto& entry: entries)
            release(entry.item);

        entries.clear();
    }

    void clear() { entries.clear(); }

private:
    struct Entry
    {
        T item;
        std::uint64_t fenceValue = 0;
        bool stamped = false;
    };

    Vector<Entry> entries;
};
} // namespace eacp::GPU::FencedPools
