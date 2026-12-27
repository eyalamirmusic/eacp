#import <Metal/Metal.h>

#include "DispatchGroups-Apple.h"
#include "PreparedComputeCapture.h"

#include "../Device/Device.h"

#include <eacp/Core/ObjC/ObjC.h>

namespace eacp::GPU
{
namespace
{
struct RetainedRange
{
    explicit operator bool() const { return buffer; }

    ObjC::Ptr<NSObject<MTLBuffer>> buffer;
    NSUInteger offset = 0;
    Span<std::uint8_t> bytes;
};

RetainedRange retain(const BufferRange& range)
{
    auto buffer = (__bridge NSObject<MTLBuffer>*) range.buffer->nativeBuffer();
    auto* contents = static_cast<std::uint8_t*>([buffer contents]);

    return {ObjC::attachPtr(buffer),
            (NSUInteger) range.offset,
            {contents + range.offset, range.bytes}};
}
} // namespace

struct PreparedCompute::Native
{
    Native() = default;

    explicit Native(const Capture& captured)
        : groups(captured.groups)
    {
        pipeline.reset((__bridge NSObject<MTLComputePipelineState>*)
                           captured.pipeline->nativeState());

        for (auto slot = 0; slot < maxBuffers; ++slot)
            if (captured.buffers[slot].isValid())
                ranges[slot] = retain(captured.buffers[slot]);
    }

    id<MTLCommandBuffer> lastSubmission() const
    {
        return (id<MTLCommandBuffer>) commandBuffer.get();
    }

    bool encode(id<MTLCommandBuffer> buffer,
                const void* uniforms,
                int uniformByteSize)
    {
        auto encoder = [buffer computeCommandEncoder];

        if (encoder == nil)
            return false;

        [encoder setComputePipelineState:pipeline.get()];

        for (auto slot = 0; slot < maxBuffers; ++slot)
            if (auto& range = ranges[slot])
                [encoder setBuffer:range.buffer.get()
                            offset:range.offset
                           atIndex:(NSUInteger) slot];

        [encoder setBytes:uniforms
                   length:(NSUInteger) uniformByteSize
                  atIndex:ComputePass::uniformBase];

        Detail::encodeGroups(encoder, groups);
        [encoder endEncoding];
        return true;
    }

    ObjC::Ptr<NSObject<MTLComputePipelineState>> pipeline;
    Array<RetainedRange, maxBuffers> ranges {};
    DispatchGroups groups;
    ObjC::Ptr<NSObject<MTLCommandBuffer>> commandBuffer;
};

bool PreparedCompute::isSupported(const Device& device)
{
    return device.isValid();
}

Pimpl<PreparedCompute::Native> PreparedCompute::makeEmptyNative()
{
    return {};
}

Pimpl<PreparedCompute::Native> PreparedCompute::makeNative(Device&,
                                                           const Capture& captured)
{
    return {captured};
}

bool PreparedCompute::submitNative(const void* uniforms, int uniformByteSize)
{
    @autoreleasepool
    {
        auto queue = (__bridge id<MTLCommandQueue>) device->nativeQueue();
        auto buffer = [queue commandBuffer];

        if (buffer == nil || !impl->encode(buffer, uniforms, uniformByteSize))
            return false;

        impl->commandBuffer.reset((NSObject<MTLCommandBuffer>*) buffer);
        device->trackSubmittedWork((__bridge void*) buffer);
        [buffer commit];
        return true;
    }
}

bool PreparedCompute::isComplete() const
{
    auto buffer = impl->lastSubmission();

    if (buffer == nil)
        return true;

    const auto status = buffer.status;

    return status == MTLCommandBufferStatusCompleted
           || status == MTLCommandBufferStatusError;
}

bool PreparedCompute::failed() const
{
    return impl->lastSubmission().status == MTLCommandBufferStatusError;
}

void PreparedCompute::waitNative()
{
    @autoreleasepool
    {
        [impl->lastSubmission() waitUntilCompleted];
    }
}

Span<std::uint8_t> PreparedCompute::nativeBytes(int slot) const
{
    return impl->ranges[slot].bytes;
}
} // namespace eacp::GPU
