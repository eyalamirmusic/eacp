#include "FrameTimer.h"
#include "PassShares.h"

namespace eacp::GPU
{
bool FrameTimer::isSupported() const
{
    return timestamps.isSupported();
}

const FrameTimings& FrameTimer::lastTimings() const
{
    return latest;
}

void FrameTimer::beginFrame(std::uint64_t frameIndex, Device& device)
{
    drainCompleted(device);

    const auto next = (int) (frameIndex % (std::uint64_t) GpuTimestamps::slotCount);

    if (slots[next].pending)
    {
        current = -1;
        return;
    }

    current = next;
    passCount = 0;

    slots[current].frameIndex = frameIndex;

    timestamps.beginSlot(current, device);
}

int FrameTimer::beginPass(std::string_view label)
{
    if (current < 0 || (label.empty() && scope.empty()) || !timestamps.isSupported())
        return -1;

    if (passCount >= GpuTimestamps::maxTimedPasses)
        return -1;

    auto& labels = slots[current].labels;

    if (labels.size() <= passCount)
        labels.resize(passCount + 1);

    auto& name = labels[passCount];

    if (scope.empty())
        name.assign(label);
    else
    {
        name.assign(scope);

        if (!label.empty())
            name.append("/").append(label);
    }

    return passCount++;
}

std::string_view FrameTimer::setScope(std::string_view scopeToUse)
{
    auto previous = scope;
    scope = scopeToUse;
    return previous;
}

int FrameTimer::suspend()
{
    const auto slot = current;
    current = -1;
    return slot;
}

void FrameTimer::resume(int slot)
{
    current = slot;
}

void FrameTimer::beginRecording(void* nativeCommandBuffer)
{
    if (current >= 0)
        timestamps.beginRecording(current, nativeCommandBuffer);
}

void* FrameTimer::nativeSamples() const
{
    return current < 0 ? nullptr : timestamps.nativeSamples(current);
}

void FrameTimer::endFrame(void* nativeCommandBuffer)
{
    if (current < 0)
        return;

    slots[current].passCount = passCount;
    slots[current].pending =
        timestamps.endSlot(current, passCount, nativeCommandBuffer);
}

void FrameTimer::noteSubmitted(std::uint64_t fenceValue)
{
    if (current >= 0)
        timestamps.noteSubmitted(current, fenceValue);
}

void FrameTimer::drainCompleted(const Device& device)
{
    for (auto slot = 0; slot < GpuTimestamps::slotCount; ++slot)
    {
        auto& entry = slots[slot];

        if (!entry.pending || !timestamps.isSlotComplete(slot, device))
            continue;

        PassActivity activity[GpuTimestamps::maxTimedPasses] = {};
        const auto frameTime =
            timestamps.resolveSlot(slot, entry.passCount, activity);

        entry.pending = false;

        if (entry.frameIndex < latest.frameIndex)
            continue;

        double shares[GpuTimestamps::maxTimedPasses] = {};
        double spans[GpuTimestamps::maxTimedPasses] = {};
        sharePassTimes(activity, entry.passCount, shares, spans);

        latest.frameIndex = entry.frameIndex;
        latest.milliseconds = frameTime;
        latest.passes.resize(entry.passCount);

        for (auto pass = 0; pass < entry.passCount; ++pass)
        {
            latest.passes[pass].label = entry.labels[pass];
            latest.passes[pass].milliseconds = shares[pass];
            latest.passes[pass].spanMilliseconds = spans[pass];
        }
    }
}
} // namespace eacp::GPU
