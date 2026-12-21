#import <Metal/Metal.h>

#include "Buffer.h"
#include "BufferBytes.h"

#include "../Device/Device.h"

#include <eacp/Core/ObjC/ObjC.h>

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

    Span<std::uint8_t> contents() const
    {
        return {static_cast<std::uint8_t*>([buffer.get() contents]),
                [buffer.get() length]};
    }

    void write(Span<const std::uint8_t> data, std::int64_t offset)
    {
        copyBytes(contents().subspan(offset), data);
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

void Buffer::readNative(Span<std::uint8_t> dst, std::int64_t offset) const
{
    if (impl->device != nullptr)
        impl->device->waitForSubmittedWork();

    copyBytes(dst, impl->contents().subspan(offset, dst.getSize()));
}

void Buffer::writeOrdered(Span<const std::uint8_t> data, std::int64_t offset)
{
    if (impl->device != nullptr)
        impl->device->waitForSubmittedWork();

    impl->write(data, offset);
}

void Buffer::writeUnordered(Span<const std::uint8_t> data, std::int64_t offset)
{
    impl->write(data, offset);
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
