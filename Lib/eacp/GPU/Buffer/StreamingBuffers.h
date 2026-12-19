#pragma once

#include "Buffer.h"

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>

namespace eacp::GPU
{
// Per-frame arenas for data rewritten every Frame; not for CommandBuffers
// submitted outside one, which should use a plain Buffer.
class StreamingBuffers
{
public:
    explicit StreamingBuffers(BufferUsage usage);

    // The range stays valid for framesInFlight frames. Slices start on
    // `alignment` boundaries.
    BufferRange write(const void* data, std::int64_t bytes);

    // framesInFlight once every pool is warm.
    int bufferCount() const;

    std::int64_t bytesReserved() const;

    static constexpr int framesInFlight = 3;
    static constexpr int alignment = 256;

private:
    struct Pool
    {
        OwnedVector<Buffer> arenas;
        std::uint64_t frame = 0;
        std::int64_t used = 0;
        std::int64_t streamed = 0;
        std::int64_t highWater = 0;
    };

    void beginFrame(Pool& pool, std::uint64_t frame);
    Buffer& arenaFor(Pool& pool, std::int64_t bytes);

    BufferUsage usage;
    Pool pools[framesInFlight];
};
} // namespace eacp::GPU
