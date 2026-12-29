#pragma once

#import <Metal/Metal.h>

#include "../Buffer/StreamingBuffers.h"
#include "../Device/Device.h"

#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/Utils/Containers.h>

#include <algorithm>
#include <cstdint>

namespace eacp::GPU
{
// Orders the reuse of StreamingBuffers and RetainedBuffers arenas while
// off-screen frames are committed without waiting. Main thread only.
class FramesInFlight
{
public:
    static FramesInFlight& of(Device& device)
    {
        return device.perDevice<FramesInFlight>();
    }

    void noteFrame(std::uint64_t index, id<MTLCommandBuffer> buffer)
    {
        auto& frame = frames[slotOf(index)];
        frame.index = index;
        frame.buffer.reset((NSObject<MTLCommandBuffer>*) buffer);
    }

    void noteUnwaitedFrame(std::uint64_t index, id<MTLCommandBuffer> buffer)
    {
        noteFrame(index, buffer);
        lastUnwaited = std::max(lastUnwaited, index);
    }

    bool canBeginWithoutWaiting(std::uint64_t index) const
    {
        auto buffer = frameSharingArenasWith(index);

        return buffer == nil || buffer.status == MTLCommandBufferStatusCompleted
               || buffer.status == MTLCommandBufferStatusError;
    }

    void waitToBegin(std::uint64_t index) const
    {
        [frameSharingArenasWith(index) waitUntilCompleted];
    }

private:
    struct CommittedFrame
    {
        std::uint64_t index = 0;
        ObjC::Ptr<NSObject<MTLCommandBuffer>> buffer;
    };

    static int slotOf(std::uint64_t index)
    {
        return (int) (index % (std::uint64_t) StreamingBuffers::framesInFlight);
    }

    id<MTLCommandBuffer> frameSharingArenasWith(std::uint64_t index) const
    {
        const auto& frame = frames[slotOf(index)];

        if (frame.index >= index || frame.index > lastUnwaited)
            return nil;

        return (id<MTLCommandBuffer>) frame.buffer.get();
    }

    Array<CommittedFrame, StreamingBuffers::framesInFlight> frames;
    std::uint64_t lastUnwaited = 0;
};
} // namespace eacp::GPU
