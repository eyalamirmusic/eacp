#pragma once

#include "Buffer.h"
#include "StreamingBuffers.h"

#include "../Device/Device.h"

#include <eacp/Core/Utils/Containers.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

namespace eacp::GPU
{
// A run of elements in a RetainedInstances: where it starts and how many.
struct RetainedRun
{
    bool isEmpty() const { return count == 0; }

    bool operator==(const RetainedRun& other) const = default;

    int offset = 0;
    int count = 0;
};

// Elements kept on the GPU from one frame to the next, in runs that stay where
// they were put, so a frame that changed nothing uploads nothing and one that
// changed a few elements uploads those.
//
// The CPU copy is the truth. Every element remembers the write that last
// changed it, and sync() brings this frame's buffer up to date by uploading
// only the runs written since that buffer was last synced - a run bridging up
// to bridgedGap unchanged elements, so a scattered write is a handful of
// copies rather than one per element.
//
// There is one buffer per frame that may be in flight, picked by the device's
// frame counter exactly as StreamingBuffers picks its pools, so a buffer is
// written only when the frame that last drew from it is done. Each catches up
// on its own, which is why one change costs an upload on each of the next
// framesInFlight frames and then nothing.
//
// A run is taken where a run of exactly the same length was released, or at
// the end. A released run's elements stay where they are until it is taken
// again; the owner stops referring to them, which is the whole of freeing.
// Releasing while a frame still in flight draws from the run is the owner's
// to avoid (ShapeBatch defers its releases to the next frame).
//
// Header-only: a template over the element, with nothing backend-specific
// beyond the Buffer it writes into.
template <typename T>
class RetainedInstances
{
public:
    explicit RetainedInstances(BufferUsage usageToUse = BufferUsage::Storage)
        : usage(usageToUse)
    {
    }

    RetainedRun add(const T* elements, int count)
    {
        if (count <= 0)
            return {};

        auto run = takeRun(count);
        store(run.offset, elements, count, true);
        return run;
    }

    RetainedRun add(const T& element) { return add(&element, 1); }

    // Overwrites count elements from offset, growing the store when they run
    // past its end, and marks dirty only the elements whose bytes changed.
    // Returns how many did - zero for a write of what was already there, which
    // is the case that makes retaining worth it.
    int write(int offset, const T* elements, int count)
    {
        return store(offset, elements, count, false);
    }

    int replace(const RetainedRun& run, const T* elements)
    {
        return write(run.offset, elements, run.count);
    }

    void release(const RetainedRun& run)
    {
        if (run.isEmpty())
            return;

        freed[run.count].add(run.offset);
        freeCount += run.count;
    }

    // Forgets every element and run. Every buffer is rewritten whole on its
    // next sync.
    void clear()
    {
        values.clear();
        written.clear();
        freed.clear();
        freeCount = 0;
        latestWrite = 0;
        ++epoch;
    }

    int size() const { return values.size(); }
    const T* data() const { return values.data(); }
    const T& operator[](int index) const { return values[index]; }
    int countFree() const { return freeCount; }

    // This frame's buffer, brought up to date by uploading the runs written
    // since it was last synced; null while the store is empty. Safe to call
    // more than once a frame: a second call uploads only what was written
    // between the two.
    const Buffer* sync()
    {
        uploaded = 0;

        if (values.empty())
            return nullptr;

        auto frame = Device::shared().frameIndex();
        auto& slot = slots[(int) (frame % framesInFlight)];

        if (slot.frame != frame)
        {
            slot.frame = frame;
            slot.retired.clear();
        }

        if (slot.capacity < values.size())
            grow(slot, values.size());

        if (slot.epoch != epoch)
        {
            slot.epoch = epoch;
            slot.synced = 0;
        }

        auto& buffer = *slot.buffer;

        forEachRunWrittenSince(slot.synced,
                               [&](int offset, int count)
                               {
                                   buffer.updateUnordered(values.data() + offset,
                                                          bytesOf(count),
                                                          bytesOf(offset));
                                   uploaded += count;
                               });

        slot.synced = latestWrite;
        return &buffer;
    }

    // How many elements the last sync() uploaded.
    int lastUploadCount() const { return uploaded; }

    // Calls visit(offset, count) for each run written after `since`, in order.
    template <typename Visit>
    void forEachRunWrittenSince(std::uint64_t since, Visit&& visit) const
    {
        if (latestWrite <= since)
            return;

        auto index = 0;

        while (index < written.size())
        {
            if (written[index] <= since)
            {
                ++index;
                continue;
            }

            auto end = index + 1;

            for (auto next = end; next < written.size() && next - end <= bridgedGap;
                 ++next)
                if (written[next] > since)
                    end = next + 1;

            visit(index, end - index);
            index = end;
        }
    }

    std::uint64_t getLatestWrite() const { return latestWrite; }

    static constexpr int framesInFlight = StreamingBuffers::framesInFlight;

    // How many unchanged elements a run of changed ones bridges.
    static constexpr int bridgedGap = 16;

private:
    struct Slot
    {
        std::unique_ptr<Buffer> buffer;
        std::vector<std::unique_ptr<Buffer>> retired;
        int capacity = 0;
        std::uint64_t frame = ~std::uint64_t {0};
        std::uint64_t epoch = 0;
        std::uint64_t synced = 0;
    };

    static std::int64_t bytesOf(int count)
    {
        return (std::int64_t) sizeof(T) * count;
    }

    RetainedRun takeRun(int count)
    {
        if (auto found = freed.find(count);
            found != freed.end() && !found->second.empty())
        {
            auto offset = found->second.back();
            found->second.pop_back();
            freeCount -= count;
            return {offset, count};
        }

        return {values.size(), count};
    }

    int store(int offset, const T* elements, int count, bool force)
    {
        if (count <= 0 || offset < 0)
            return 0;

        if (offset + count > values.size())
        {
            values.resize(offset + count);
            written.resize(offset + count, 0);
            force = true;
        }

        auto stamp = latestWrite + 1;
        auto changed = 0;

        for (auto index = 0; index < count; ++index)
        {
            auto& target = values[offset + index];

            if (!force && std::memcmp(&target, elements + index, sizeof(T)) == 0)
                continue;

            target = elements[index];
            written[offset + index] = stamp;
            ++changed;
        }

        if (changed > 0)
            latestWrite = stamp;

        return changed;
    }

    // Half again what is needed, so a store growing a little each frame does
    // not reallocate on each of them. The old buffer is kept until this slot
    // comes round again: a draw earlier in this same frame may still read it.
    void grow(Slot& slot, int count)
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

    static constexpr int smallestCapacity = 256;

    BufferUsage usage;
    Vector<T> values;
    Vector<std::uint64_t> written;
    std::unordered_map<int, Vector<int>> freed;
    int freeCount = 0;
    std::uint64_t latestWrite = 0;
    std::uint64_t epoch = 1;
    int uploaded = 0;
    Slot slots[framesInFlight];
};
} // namespace eacp::GPU
