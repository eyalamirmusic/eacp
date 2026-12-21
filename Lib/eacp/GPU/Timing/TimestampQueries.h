#pragma once

#include "GpuTimestamps.h"

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>

namespace eacp::GPU
{
struct PassActivity;
}

// One slot's timestamp query layout on Vulkan and D3D12: a start and an end
// query per pass, then the frame's start and end.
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

// ticks holds perSlot values, zero where the GPU wrote none.
bool wroteNone(Span<const std::uint64_t> ticks);

// Fills activity[0..passCount) relative to the frame start and returns the
// frame's GPU time in milliseconds.
double resolve(Span<const std::uint64_t> ticks,
               int passCount,
               double millisecondsPerTick,
               PassActivity* activity);
} // namespace eacp::GPU::TimestampQueries
