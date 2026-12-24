#pragma once

#include "GpuTimestamps.h"

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>

namespace eacp::GPU
{
struct PassActivity;
}

// One slot's timestamp query layout on Vulkan, D3D12 and WebGPU: a start and an
// end query per pass, then the frame's start and end.
namespace eacp::GPU::TimestampQueries
{
constexpr int passStart(int pass)
{
    return pass * 2;
}

constexpr int passEnd(int pass)
{
    return pass * 2 + 1;
}

constexpr int frameStart = GpuTimestamps::maxTimedPasses * 2;
constexpr int frameEnd = frameStart + 1;
constexpr int perSlot = frameEnd + 1;

// WebGPU timestamps passes alone: sets the frame's start and end, in nanosecond
// ticks, to the earliest start and latest end its passes wrote. Zeroes a pass
// whose ticks are missing or run backwards, or that started before `earliest` or
// maxFrameNanoseconds before the latest end, as leftovers of an earlier frame do.
void spanFrameOverPasses(Span<std::uint64_t> ticks,
                         int passCount,
                         std::uint64_t earliest = 0);

constexpr std::uint64_t maxFrameNanoseconds = 10'000'000'000;

// ticks holds perSlot values, zero where the GPU wrote none.
bool wroteNone(Span<const std::uint64_t> ticks);

// Fills activity[0..passCount) relative to the frame start and returns the
// frame's GPU time in milliseconds.
double resolve(Span<const std::uint64_t> ticks,
               int passCount,
               double millisecondsPerTick,
               PassActivity* activity);
} // namespace eacp::GPU::TimestampQueries
