#pragma once

#include "Buffer.h"
#include "StreamingBuffers.h"

#include <eacp/Core/Utils/Containers.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace eacp::GPU
{
// A run of elements in a RetainedBuffers: where it starts and how many.
struct RetainedRun
{
    bool isEmpty() const { return count == 0; }

    bool operator==(const RetainedRun& other) const = default;

    int offset = 0;
    int count = 0;
};

// Elements kept on the GPU from one frame to the next, in runs that stay where
// they were put, so a frame that changed nothing uploads nothing and one that
// changed a few elements uploads those. Untyped: an element is elementSize
// bytes, compared and copied as bytes. RetainedInstances<T> is the typed face.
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
// again; the owner stops referring to them, which is the whole of freeing -
// unless setBlankOnRelease asks for them to be overwritten, for an owner that
// draws the whole buffer rather than the runs it holds. Releasing while a
// frame still in flight draws from the run is the owner's to avoid
// (ShapeBatch defers its releases to the next frame).
class RetainedBuffers
{
public:
    RetainedBuffers(int elementSizeToUse, BufferUsage usageToUse);

    RetainedRun add(const void* elements, int count);

    // Overwrites count elements from offset, growing the store when they run
    // past its end, and marks dirty only the elements whose bytes changed.
    // Returns how many did - zero for a write of what was already there, which
    // is the case that makes retaining worth it. Elements a write skips over
    // when growing the store are zero bytes.
    int write(int offset, const void* elements, int count);

    void release(const RetainedRun& run);

    // Whether release() writes `blankElement` over every element of the run
    // it frees, so the next syncs upload it and a draw over the whole buffer
    // stops showing what was released. Off by default, which costs a release
    // nothing. A null blankElement is one of zero bytes. Kept across clear().
    void setBlankOnRelease(bool shouldBlank, const void* blankElement = nullptr);
    bool blanksOnRelease() const { return !blank.empty(); }

    // Forgets every element and run. Every buffer is rewritten whole on its
    // next sync.
    void clear();

    int size() const { return written.size(); }
    const std::byte* data() const { return values.data(); }
    int countFree() const { return freeCount; }
    int getElementSize() const { return elementSize; }

    // This frame's buffer, brought up to date by uploading the runs written
    // since it was last synced; null while the store is empty. Safe to call
    // more than once a frame: a second call uploads only what was written
    // between the two.
    const Buffer* sync();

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

    std::int64_t bytesOf(int count) const;
    std::byte* elementAt(int index);
    RetainedRun takeRun(int count);
    int store(int offset, const std::byte* elements, int count, bool force);
    void grow(Slot& slot, int count);

    static constexpr int smallestCapacity = 256;

    int elementSize;
    BufferUsage usage;
    Vector<std::byte> values;
    Vector<std::uint64_t> written;
    Vector<std::byte> blank;
    std::unordered_map<int, Vector<int>> freed;
    int freeCount = 0;
    std::uint64_t latestWrite = 0;
    std::uint64_t epoch = 1;
    int uploaded = 0;
    Slot slots[framesInFlight];
};
} // namespace eacp::GPU
