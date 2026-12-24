#pragma once

#include <eacp/Core/Utils/Pimpl.h>

#include <cstdint>

namespace eacp::GPU
{
class Device;
struct PassActivity;

// The backend half of frame timing: a fixed set of slots, each holding one
// in-flight frame's raw GPU timestamps.
class GpuTimestamps
{
public:
    GpuTimestamps();
    ~GpuTimestamps();

    GpuTimestamps(const GpuTimestamps&) = delete;
    GpuTimestamps& operator=(const GpuTimestamps&) = delete;

    // False until the first beginSlot; can turn false once resolveSlot finds
    // the adapter writes no timestamps.
    bool isSupported() const;

    void beginSlot(int slot, Device& device);

    void beginRecording(int slot, void* nativeCommandBuffer);

    // An MTLCounterSampleBuffer, ID3D12QueryHeap, VkQueryPool or WGPUQuerySet.
    // Null when timing is off or unsupported.
    void* nativeSamples(int slot) const;

    // Returns whether the slot will have something to report; the caller must
    // not leave a slot pending when it returns false.
    bool endSlot(int slot, int passCount, void* nativeCommandBuffer);

    void noteSubmitted(int slot, std::uint64_t fenceValue);

    // resolveSlot only once this is true.
    bool isSlotComplete(int slot, const Device& device) const;

    // Fills activity[0..passCount) on one origin and returns the frame's GPU
    // time in milliseconds, or zero where the backend cannot say.
    double resolveSlot(int slot, int passCount, PassActivity* activity);

    static constexpr int slotCount = 4;

    // A labelled pass past this many in one frame runs untimed.
    static constexpr int maxTimedPasses = 128;

private:
    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::GPU
