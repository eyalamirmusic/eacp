#pragma once

#include "FrameTimings.h"
#include "GpuTimestamps.h"

#include <eacp/Core/Utils/Containers.h>

#include <string_view>

namespace eacp::GPU
{
class Device;

// Times each labelled pass of a frame on the GPU, a few frames late. Owned by
// Device and driven by Frame.
class FrameTimer
{
public:
    void beginFrame(std::uint64_t frameIndex, Device& device);

    // The pass's ordinal in this frame, or -1 when the pass is not timed.
    int beginPass(std::string_view label);

    // Times every pass begun until the next call under `scope`, an unlabelled
    // one as `scope` and a labelled one as "scope/label"; empty turns it off.
    // Returns the scope it replaced. `scope` must outlive the next call.
    std::string_view setScope(std::string_view scope);

    // endFrame before the commit, noteSubmitted after it.
    void endFrame(void* nativeCommandBuffer);
    void noteSubmitted(std::uint64_t fenceValue);

    // Null when this frame is not being timed.
    void* nativeSamples() const;

    // Stops timing the frame in progress and returns its slot for resume.
    int suspend();
    void resume(int slot);

    void beginRecording(void* nativeCommandBuffer);

    // Empty, with a zero frameIndex, until the GPU has reported a frame.
    const FrameTimings& lastTimings() const;

    // Meaningful only once a frame has begun.
    bool isSupported() const;

private:
    void drainCompleted(const Device& device);

    struct Slot
    {
        Vector<std::string> labels;

        std::uint64_t frameIndex = 0;
        int passCount = 0;
        bool pending = false;
    };

    GpuTimestamps timestamps;

    Array<Slot, GpuTimestamps::slotCount> slots;

    FrameTimings latest;

    std::string_view scope;

    // -1 when the frame is not being timed.
    int current = -1;
    int passCount = 0;
};
} // namespace eacp::GPU
