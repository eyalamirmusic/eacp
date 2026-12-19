#import <Metal/Metal.h>

#include "OcclusionQueries.h"

#include "../Device/Device.h"

#include <eacp/Core/ObjC/ObjC.h>

#include <algorithm>
#include <cstring>

namespace eacp::GPU
{
struct OcclusionQueries::Native
{
    ObjC::Ptr<NSObject<MTLBuffer>> results;

    // Retained: the command buffer itself is autoreleased.
    ObjC::Ptr<NSObject<MTLCommandBuffer>> lastWriter;

    Device* device = nullptr;
    int count = 0;
};

OcclusionQueries::OcclusionQueries(Device& device, int count)
{
    impl->device = &device;

    if (count < 1 || !device.supportsOcclusionQueries())
        return;

    auto metal = (__bridge id<MTLDevice>) device.nativeDevice();
    const auto bytes = (NSUInteger) count * sizeof(std::uint64_t);
    auto buffer = [metal newBufferWithLength:bytes
                                     options:MTLResourceStorageModeShared];

    if (buffer == nil)
        return;

    std::memset(buffer.contents, 0, bytes);
    impl->results.set((NSObject<MTLBuffer>*) buffer);
    impl->count = count;
}

OcclusionQueries::~OcclusionQueries() = default;

bool OcclusionQueries::isValid() const
{
    return impl->results.get() != nil;
}

int OcclusionQueries::size() const
{
    return impl->count;
}

bool OcclusionQueries::isComplete() const
{
    auto buffer = (id<MTLCommandBuffer>) impl->lastWriter.get();

    if (buffer == nil)
        return true;

    const auto status = buffer.status;

    return status == MTLCommandBufferStatusCompleted
           || status == MTLCommandBufferStatusError;
}

void OcclusionQueries::read(std::span<std::uint64_t> results, int first) const
{
    auto buffer = (id<MTLBuffer>) impl->results.get();

    if (buffer == nil || first < 0 || first >= impl->count || results.empty())
        return;

    impl->device->assertOwningThread();

    if (auto writer = (id<MTLCommandBuffer>) impl->lastWriter.get())
        if (writer.status == MTLCommandBufferStatusCommitted
            || writer.status == MTLCommandBufferStatusScheduled)
            [writer waitUntilCompleted];

    const auto available = (std::size_t) (impl->count - first);
    const auto copied = std::min(results.size(), available);
    const auto* source = (const std::uint64_t*) buffer.contents + first;

    std::memcpy(results.data(), source, copied * sizeof(std::uint64_t));
}

void* OcclusionQueries::nativeResults() const
{
    return (__bridge void*) impl->results.get();
}

void* OcclusionQueries::nativeQueries() const
{
    return nullptr;
}

void OcclusionQueries::notePass(void* nativeRecording)
{
    if (nativeRecording != nullptr)
        impl->lastWriter.reset((__bridge NSObject<MTLCommandBuffer>*) nativeRecording);
}
} // namespace eacp::GPU
