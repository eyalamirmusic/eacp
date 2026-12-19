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

    void write(const void* data, std::int64_t bytes, std::int64_t offset)
    {
        auto metalBuffer = buffer.get();

        if (metalBuffer == nil || data == nullptr || bytes <= 0 || offset < 0
            || offset >= length)
            return;

        const auto available = length - offset;
        const auto count = bytes < available ? bytes : available;

        std::memcpy((char*) [metalBuffer contents] + offset, data, (std::size_t) count);
    }

    ObjC::Ptr<NSObject<MTLBuffer>> buffer;
    Device* device = nullptr;
    std::int64_t length = 0;
};

Buffer::Buffer(Device& device,
               const void* data,
               std::int64_t bytes,
               BufferUsage usage,
               BufferStorage storage)
    : impl(device, data, bytes, usage, storage)
{
    if (isValid())
        device.noteBufferCreated();
}

Buffer::Buffer(Device& device, ExternalMemory memory, BufferUsage usage)
    : impl(device, std::move(memory), usage)
{
    if (isValid())
        device.noteBufferCreated();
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

void Buffer::read(void* dst, std::int64_t bytes, std::int64_t offset) const
{
    if (impl->device != nullptr)
        impl->device->assertOwningThread();

    if (bytes <= 0 || offset < 0 || offset >= impl->length)
        return;

    if (impl->device != nullptr)
        impl->device->waitForSubmittedWork();

    auto available = impl->length - offset;
    auto count = bytes < available ? bytes : available;

    if (auto metalBuffer = impl->buffer.get())
        std::memcpy(
            dst, (const char*) [metalBuffer contents] + offset, (std::size_t) count);
}

void Buffer::update(const void* data, std::int64_t bytes, std::int64_t offset)
{
    if (impl->device != nullptr)
    {
        impl->device->assertOwningThread();
        impl->device->waitForSubmittedWork();
    }

    impl->write(data, bytes, offset);
}

void Buffer::updateUnordered(const void* data, std::int64_t bytes, std::int64_t offset)
{
    if (impl->device != nullptr)
        impl->device->assertOwningThread();

    impl->write(data, bytes, offset);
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
