#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>

// The CPU-visible memory the D3D12 and Vulkan contexts lend to recordings, and
// the lists of objects they keep until the GPU is done with them. Both measure
// "done" on one counter the queue advances - a fence on D3D12, a timeline
// semaphore on Vulkan - so everything here is the bookkeeping around a value of
// that counter. The backend's context is the Timeline, answering whether a
// value has passed, and supplies the rest as callables: how a buffer is made,
// how a replaced one is let go.
//
// Header-only and templated on those callables because it runs per draw. Not
// part of GPU.h.

namespace eacp::GPU::FencedPools
{
template <typename T>
concept Timeline = requires(const T& timeline, std::uint64_t value) {
    { timeline.hasCompleted(value) } -> std::convertible_to<bool>;
};

// A whole buffer lent to one recording at a time: the staging and readback
// pools. `freeAt` is the value that must pass before it can be lent again;
// `lent` covers the window before submit stamps that value.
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

// A slot of at least `bytes` for the recording whose list is `taken`: a free
// one that already fits, else a free one regrown to fit (its old buffer handed
// to `retire`, since a recording may still read it), else a new one. `make`
// is `bool(Buffer&, std::size_t)`. Null when a buffer cannot be made.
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

// The page the recording whose list is `taken` can fit `bytes` into: the one it
// is filling while it has room, else a free one big enough, else a new one of
// `pageBytes` or `bytes`, whichever is larger. `make` is
// `bool(Buffer&, std::size_t)`. Null when a buffer cannot be made.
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

// Returns a recording's slots or pages, to be lent again once `freeAt` has
// passed: 0 for a recording that never reached the GPU.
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

// A chunk of a recording's upload arena with room for `bytes`, searching
// forward from `cursor` only (a chunk it passed was too full for an earlier
// request), else a new one of `chunkBytes` or `bytes`, whichever is larger.
// `make` is `bool(Chunk&)` with the capacity already set. Null on failure.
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

// Ready to be filled from the start again: only once the recording's value has
// passed.
template <typename Chunk>
void rewind(Vector<Chunk>& chunks, int& cursor)
{
    for (auto& chunk: chunks)
        chunk.used = 0;

    cursor = 0;
}

// Retire lists hold entries with `fenceValue` and `stamped`. An entry is
// retired unstamped, because a recording that names it may still be open and
// an open recording has no value yet; the owner stamps them all with the last
// submitted value once nothing is recording, the first moment that value is
// sound.
template <typename Entry>
void stampUnstamped(Vector<Entry>& entries, std::uint64_t value)
{
    for (auto& entry: entries)
    {
        if (!entry.stamped)
        {
            entry.fenceValue = value;
            entry.stamped = true;
        }
    }
}

// Removes each stamped entry whose own value has passed, handing it to
// `release` first.
template <typename Entry, typename Release>
void releaseCompleted(Vector<Entry>& entries,
                      const Timeline auto& timeline,
                      Release&& release)
{
    entries.eraseIf(
        [&](Entry& entry)
        {
            if (!entry.stamped || !timeline.hasCompleted(entry.fenceValue))
                return false;

            release(entry);
            return true;
        });
}
} // namespace eacp::GPU::FencedPools
