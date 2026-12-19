#include "StreamingBuffers.h"

#include "../Device/Device.h"

#include <algorithm>
#include <cstdint>

namespace eacp::GPU
{
namespace
{
constexpr std::int64_t minimumArenaBytes = 64 * 1024;

#if defined(__EMSCRIPTEN__)
constexpr std::int64_t maximumArenaBytes = 64 * 1024 * 1024;
#else
constexpr std::int64_t maximumArenaBytes = std::int64_t {1} << 62;
#endif

std::int64_t alignedUp(std::int64_t bytes)
{
    constexpr std::int64_t mask = StreamingBuffers::alignment - 1;

    return (bytes + mask) & ~mask;
}

std::int64_t grownCapacity(std::int64_t needed, std::int64_t current)
{
    auto capacity = std::max(current, minimumArenaBytes);

    while (capacity < needed && capacity < maximumArenaBytes)
        capacity *= 2;

    return std::min(capacity, maximumArenaBytes);
}
} // namespace

StreamingBuffers::StreamingBuffers(BufferUsage usageToUse)
    : usage(usageToUse)
{
}

void StreamingBuffers::beginFrame(Pool& pool, std::uint64_t frame)
{
    pool.frame = frame;
    pool.used = 0;
    pool.streamed = 0;

    if (pool.arenas.size() <= 1)
        return;

    if (pool.arenas.back()->size() >= pool.highWater)
    {
        auto kept = std::move(pool.arenas.back());

        pool.arenas.clear();
        pool.arenas.add(std::move(kept));

        return;
    }

    pool.arenas.clear();
    pool.arenas.createNew(Device::shared(),
                          nullptr,
                          grownCapacity(pool.highWater, 0),
                          usage,
                          BufferStorage::Streaming);
}

Buffer& StreamingBuffers::arenaFor(Pool& pool, std::int64_t bytes)
{
    if (!pool.arenas.empty())
    {
        auto& current = *pool.arenas.back();

        if (pool.used + bytes <= current.size())
            return current;
    }

    const auto current = pool.arenas.empty() ? 0 : pool.arenas.back()->size();

    pool.used = 0;

    return pool.arenas.createNew(
        Device::shared(),
        nullptr,
        std::max(grownCapacity(pool.streamed + bytes, current * 2), bytes),
        usage,
        BufferStorage::Streaming);
}

BufferRange StreamingBuffers::write(const void* data, std::int64_t bytes)
{
    const auto frame = Device::shared().frameIndex();
    auto& pool = pools[(int) (frame % (std::uint64_t) framesInFlight)];

    if (pool.frame != frame)
        beginFrame(pool, frame);

    if (data == nullptr || bytes <= 0)
    {
        auto& arena = arenaFor(pool, 0);

        return {&arena, pool.used, 0};
    }

    auto& arena = arenaFor(pool, bytes);
    const auto offset = pool.used;

    arena.updateUnordered(data, bytes, offset);

    const auto taken = alignedUp(bytes);

#if defined(__EMSCRIPTEN__)
    if (taken > bytes)
    {
        static constexpr std::uint8_t zeros[alignment] = {};
        arena.updateUnordered(zeros, taken - bytes, offset + bytes);
    }
#endif

    pool.used += taken;
    pool.streamed += taken;
    pool.highWater = std::max(pool.highWater, pool.streamed);

    return {&arena, offset, bytes};
}

int StreamingBuffers::bufferCount() const
{
    auto total = 0;

    for (const auto& pool: pools)
        total += pool.arenas.size();

    return total;
}

std::int64_t StreamingBuffers::bytesReserved() const
{
    auto total = std::int64_t {0};

    for (const auto& pool: pools)
        for (const auto& arena: pool.arenas)
            total += arena->size();

    return total;
}
} // namespace eacp::GPU
