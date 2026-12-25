#include "BlockRing.h"

#include <algorithm>
#include <new>

namespace eacp::Threads
{
namespace
{
constexpr auto blockRingAlignment = std::align_val_t {BlockRing::cacheLineBytes};

std::size_t blockRingStride(int recordBytes)
{
    constexpr auto line = std::size_t {BlockRing::cacheLineBytes};
    return (static_cast<std::size_t>(recordBytes) + line - 1) / line * line;
}
} // namespace

BlockRing::BlockRing(int recordBytesToUse, int capacityToUse)
    : bytesPerRecord(std::max(recordBytesToUse, 1))
    , recordCount(std::max(capacityToUse, 1))
    , recordStride(blockRingStride(bytesPerRecord))
    , records(makeZeroedBytes(recordStride * static_cast<std::size_t>(recordCount)))
{
}

void BlockRing::FreeAligned::operator()(std::uint8_t* bytes) const noexcept
{
    ::operator delete[](bytes, blockRingAlignment);
}

BlockRing::AlignedBytes BlockRing::makeZeroedBytes(std::size_t size)
{
    auto* bytes =
        static_cast<std::uint8_t*>(::operator new[](size, blockRingAlignment));
    std::fill_n(bytes, size, std::uint8_t {0});

    return AlignedBytes {bytes};
}

int BlockRing::recordBytes() const noexcept
{
    return bytesPerRecord;
}

int BlockRing::capacity() const noexcept
{
    return recordCount;
}

Span<std::uint8_t> BlockRing::nextWritable() noexcept
{
    auto position = written.value.load(std::memory_order_relaxed);
    auto oldest = read.value.load(std::memory_order_acquire);

    if (position - oldest >= static_cast<std::uint64_t>(recordCount))
        return {};

    return {recordAt(position), bytesPerRecord};
}

void BlockRing::commitWrite() noexcept
{
    auto position = written.value.load(std::memory_order_relaxed);
    written.value.store(position + 1, std::memory_order_release);
}

Span<const std::uint8_t> BlockRing::nextReadable() const noexcept
{
    auto position = read.value.load(std::memory_order_relaxed);

    if (position == written.value.load(std::memory_order_acquire))
        return {};

    return {recordAt(position), bytesPerRecord};
}

void BlockRing::commitRead() noexcept
{
    auto position = read.value.load(std::memory_order_relaxed);
    read.value.store(position + 1, std::memory_order_release);
}

bool BlockRing::isEmpty() const noexcept
{
    auto oldest = read.value.load(std::memory_order_acquire);
    return oldest == written.value.load(std::memory_order_acquire);
}

std::uint8_t* BlockRing::recordAt(std::uint64_t position) const noexcept
{
    auto index =
        static_cast<std::size_t>(position % static_cast<std::uint64_t>(recordCount));

    return records.get() + index * recordStride;
}
} // namespace eacp::Threads
