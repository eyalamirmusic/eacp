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
struct RetainedRun
{
    bool isEmpty() const { return count == 0; }

    bool operator==(const RetainedRun& other) const = default;

    int offset = 0;
    int count = 0;
};

// Elements kept on the GPU across frames; sync() uploads only what changed.
// Don't release a run a frame still in flight draws from.
class RetainedBuffers
{
public:
    RetainedBuffers(int elementSizeToUse, BufferUsage usageToUse);

    RetainedRun add(const void* elements, int count);

    // Returns how many elements changed. Grows the store past its end,
    // zero-filling any gap.
    int write(int offset, const void* elements, int count);

    void release(const RetainedRun& run);

    // A null blankElement is all zero bytes. Kept across clear().
    void setBlankOnRelease(bool shouldBlank, const void* blankElement = nullptr);
    bool blanksOnRelease() const { return !blank.empty(); }

    void clear();

    int size() const { return written.size(); }
    const std::byte* data() const { return values.data(); }
    int countFree() const { return freeCount; }
    int getElementSize() const { return elementSize; }

    // This frame's buffer, or null while empty. Safe to call more than once a
    // frame.
    const Buffer* sync();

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
