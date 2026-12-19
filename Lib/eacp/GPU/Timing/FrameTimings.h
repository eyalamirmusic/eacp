#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>
#include <string>

namespace eacp::GPU
{
struct PassTiming
{
    std::string label;

    // The pass's share of the frame; shares sum to at most the frame.
    double milliseconds = 0.0;

    // First stage start to last stage end, waiting included; not summable on
    // Metal.
    double spanMilliseconds = 0.0;
};

// The labelled passes of a frame, in encoding order, and the command buffer end
// to end.
struct FrameTimings
{
    Vector<PassTiming> passes;

    double milliseconds = 0.0;

    // Device::frameIndex() when this frame was encoded, a few frames behind the
    // current one. Zero until the first frame's numbers have come back.
    std::uint64_t frameIndex = 0;
};
} // namespace eacp::GPU
