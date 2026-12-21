#include "Buffer.h"

#include "../Device/Device.h"

#include <algorithm>
#include <optional>

namespace eacp::GPU
{
namespace
{
std::optional<Range<std::int64_t>>
    clampedRange(std::int64_t size, std::int64_t offset, std::int64_t count)
{
    if (count <= 0 || offset < 0 || offset >= size)
        return std::nullopt;

    return Range<std::int64_t> {offset, std::min(count, size - offset)};
}

std::optional<Range<std::int64_t>> transferRange(const Buffer& buffer,
                                                 const void* memory,
                                                 std::int64_t count,
                                                 std::int64_t offset)
{
    if (memory == nullptr || !buffer.isValid())
        return std::nullopt;

    return clampedRange(buffer.size(), offset, count);
}

Span<const std::uint8_t> bytesOf(const void* data, Range<std::int64_t> range)
{
    return {static_cast<const std::uint8_t*>(data), range.length};
}

void assertOnOwningThread(const Device* device)
{
    if (device != nullptr)
        device->assertOwningThread();
}
} // namespace

Buffer::Buffer(Device& device,
               const void* data,
               std::int64_t bytes,
               BufferUsage usage,
               BufferStorage storage)
    : impl(makeNative(device, data, bytes, usage, storage))
{
    if (isValid())
        device.noteBufferCreated();
}

Buffer::Buffer(Device& device, ExternalMemory memory, BufferUsage usage)
    : impl(adoptNative(device, std::move(memory), usage))
{
    if (isValid())
        device.noteBufferCreated();
}

Pimpl<Buffer::Native>
    Buffer::copyNative(Device& device, ExternalMemory memory, BufferUsage usage)
{
    const auto aligned = isPageAligned(memory);
    auto native = makeNative(device,
                             aligned ? memory.bytes : nullptr,
                             aligned ? memory.byteCount : 0,
                             usage,
                             BufferStorage::Device);
    memory.onReleased();

    return native;
}

bool Buffer::isPageAligned(const ExternalMemory& memory)
{
    const auto page = (std::uintptr_t) memoryPageSize();

    if (memory.bytes == nullptr || memory.byteCount <= 0 || page == 0)
        return false;

    return reinterpret_cast<std::uintptr_t>(memory.bytes) % page == 0;
}

void Buffer::read(void* dst, std::int64_t bytes, std::int64_t offset) const
{
    assertOnOwningThread(owningDevice());

    if (auto range = transferRange(*this, dst, bytes, offset))
        readNative({static_cast<std::uint8_t*>(dst), range->length}, range->start);
}

void Buffer::update(const void* data, std::int64_t bytes, std::int64_t offset)
{
    assertOnOwningThread(owningDevice());

    if (auto range = transferRange(*this, data, bytes, offset))
        writeOrdered(bytesOf(data, *range), range->start);
}

void Buffer::updateUnordered(const void* data,
                             std::int64_t bytes,
                             std::int64_t offset)
{
    assertOnOwningThread(owningDevice());

    if (auto range = transferRange(*this, data, bytes, offset))
        writeUnordered(bytesOf(data, *range), range->start);
}

BufferRange BufferRange::of(const Buffer& whole)
{
    return {&whole, 0, whole.size()};
}

bool BufferRange::isValid() const
{
    return buffer != nullptr && buffer->isValid();
}
} // namespace eacp::GPU
