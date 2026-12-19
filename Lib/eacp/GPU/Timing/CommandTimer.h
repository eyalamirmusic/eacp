#pragma once

#include "FrameTimings.h"
#include "GpuTimestamps.h"

#include <optional>
#include <string_view>

namespace eacp::GPU
{
class Device;

// Times the labelled passes of one off-screen command buffer. Owned and driven
// by CommandBuffer.
class CommandTimer
{
public:
    // The pass's ordinal, or -1 when the pass is not timed.
    int beginPass(std::string_view label, Device& device, void* nativeCommandBuffer);

    // Null when nothing is being timed.
    void* nativeSamples() const;

    // endRecording before the submission, noteSubmitted after it.
    void endRecording(void* nativeCommandBuffer);
    void noteSubmitted(std::uint64_t fenceValue);

    // Empty until the GPU has finished the buffer.
    const FrameTimings& timings(const Device& device);

    // False until a labelled pass has begun.
    bool isSupported() const;

private:
    static constexpr int slot = 0;

    std::optional<GpuTimestamps> timestamps;

    Vector<std::string> labels;
    FrameTimings latest;

    int passCount = 0;
    bool pending = false;
};
} // namespace eacp::GPU
