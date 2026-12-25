#pragma once

#include "../Utils/Common.h"

#include <atomic>

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

namespace eacp::Threads
{
// One producer thread, one consumer thread; wait-free, and allocation-free after
// construction. Every record starts on a cache line.
class BlockRing
{
public:
    static constexpr int cacheLineBytes = 128;

    // Both are raised to 1.
    BlockRing(int recordBytesToUse, int capacityToUse);

    BlockRing(const BlockRing&) = delete;
    BlockRing& operator=(const BlockRing&) = delete;

    int recordBytes() const noexcept;
    int capacity() const noexcept;

    // Producer thread. Empty when the ring is full, else the same record until
    // commitWrite(), holding whatever was last written there.
    Span<std::uint8_t> nextWritable() noexcept;
    void commitWrite() noexcept;

    // Consumer thread. Empty when nothing is waiting, else the oldest record
    // until commitRead(), which gives it back to the producer.
    Span<const std::uint8_t> nextReadable() const noexcept;
    void commitRead() noexcept;

    // Any thread. True means every record committed before the call was read.
    bool isEmpty() const noexcept;

private:
    struct alignas(cacheLineBytes) Position
    {
        std::atomic<std::uint64_t> value {0};
    };

    struct FreeAligned
    {
        void operator()(std::uint8_t* bytes) const noexcept;
    };

    using AlignedBytes = std::unique_ptr<std::uint8_t[], FreeAligned>;

    static AlignedBytes makeZeroedBytes(std::size_t size);

    std::uint8_t* recordAt(std::uint64_t position) const noexcept;

    Position written;
    Position read;

    int bytesPerRecord = 1;
    int recordCount = 1;
    std::size_t recordStride = 1;
    AlignedBytes records;
};
} // namespace eacp::Threads

#if defined(_MSC_VER)
#pragma warning(pop)
#endif
