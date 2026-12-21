#import <Metal/Metal.h>

#include "Buffer.h"

#include "../Device/Device.h"

#include <eacp/Core/ObjC/ObjC.h>

#include <cstring>
#include <unistd.h>

namespace eacp::GPU
{
namespace
{
std::int64_t roundedUpToPage(std::int64_t bytes)
{
    const auto page = Buffer::memoryPageSize();

    return ((bytes + page - 1) / page) * page;
}
} // namespace

struct Buffer::Native
{
    Native(Device& deviceToUse,
           const void* data,
           std::int64_t bytes,
           BufferUsage,
           BufferStorage)
        : device(&deviceToUse)
        , length(bytes)
    {
        auto metalDevice = (__bridge id<MTLDevice>) device->nativeDevice();

        if (metalDevice == nil || bytes <= 0)
            return;

        if (data != nullptr)
            buffer = [metalDevice newBufferWithBytes:data
                                              length:(NSUInteger) bytes
                                             options:MTLResourceStorageModeShared];
        else
            buffer = [metalDevice newBufferWithLength:(NSUInteger) bytes
                                              options:MTLResourceStorageModeShared];
    }

    Native(Device& deviceToUse, ExternalMemory memory, BufferUsage)
        : device(&deviceToUse)
        , length(memory.byteCount)
    {
        auto metalDevice = (__bridge id<MTLDevice>) device->nativeDevice();
        auto onReleased = std::move(memory.onReleased);

        if (metalDevice == nil || !Buffer::isPageAligned(memory))
        {
            length = 0;
            onReleased();

            return;
        }

        buffer = [metalDevice
            newBufferWithBytesNoCopy:memory.bytes
                              length:(NSUInteger) roundedUpToPage(memory.byteCount)
                             options:MTLResourceStorageModeShared
                         deallocator:^(void*, NSUInteger) { onReleased(); }];

        if (buffer.get() == nil)
        {
            length = 0;
            onReleased();
        }
    }

    char* contents() const { return (char*) [buffer.get() contents]; }

    void write(const void* data, Range<std::int64_t> range)
    {
        std::memcpy(contents() + range.start, data, (std::size_t) range.length);
    }

    ObjC::Ptr<NSObject<MTLBuffer>> buffer;
    Device* device = nullptr;
    std::int64_t length = 0;
};

Pimpl<Buffer::Native> Buffer::makeNative(Device& device,
                                         const void* data,
                                         std::int64_t bytes,
                                         BufferUsage usage,
                                         BufferStorage storage)
{
    return {device, data, bytes, usage, storage};
}

Pimpl<Buffer::Native>
    Buffer::adoptNative(Device& device, ExternalMemory memory, BufferUsage usage)
{
    return {device, std::move(memory), usage};
}

bool Buffer::canAdoptMemory(const Device& device)
{
    return device.isValid();
}

std::int64_t Buffer::memoryPageSize()
{
    return (std::int64_t) getpagesize();
}

std::int64_t Buffer::size() const
{
    return impl->length;
}

bool Buffer::isValid() const
{
    return impl->buffer.get() != nil;
}

Device* Buffer::owningDevice() const
{
    return impl->device;
}

void Buffer::readNative(void* dst, Range<std::int64_t> range) const
{
    if (impl->device != nullptr)
        impl->device->waitForSubmittedWork();

    std::memcpy(dst, impl->contents() + range.start, (std::size_t) range.length);
}

void Buffer::writeOrdered(const void* data, Range<std::int64_t> range)
{
    if (impl->device != nullptr)
        impl->device->waitForSubmittedWork();

    impl->write(data, range);
}

void Buffer::writeUnordered(const void* data, Range<std::int64_t> range)
{
    impl->write(data, range);
}

void* Buffer::nativeBuffer() const
{
    return (__bridge void*) impl->buffer.get();
}

void* Buffer::nativeReadView() const
{
    return nullptr;
}

void* Buffer::nativeWriteView() const
{
    return nullptr;
}
} // namespace eacp::GPU
