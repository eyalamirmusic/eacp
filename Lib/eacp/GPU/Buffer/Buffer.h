#pragma once

#include "../Common.h"

#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/Range.h>

#include <cstdint>

namespace eacp::GPU
{
class Device;

enum class BufferUsage
{
    Vertex,
    Index,
    Storage
};

// Streaming: rewritten by the CPU every frame and only read by the GPU, with
// no write ordered after GPU reads (StreamingBuffers orders them). A Storage
// buffer always gets Device storage.
enum class BufferStorage
{
    Device,
    Streaming
};

enum class IndexFormat
{
    UInt16,
    UInt32
};

// bytes must sit on Buffer::memoryPageSize(); byteCount may be anything.
// onReleased runs once, when the Buffer is destroyed if the memory was adopted,
// or as soon as it has been copied if not.
struct ExternalMemory
{
    void* bytes = nullptr;
    std::int64_t byteCount = 0;
    Callback onReleased = [] {};
};

// Byte counts and offsets are std::int64_t throughout.
class Buffer
{
public:
    Buffer(Device& device,
           const void* data,
           std::int64_t bytes,
           BufferUsage usage = BufferUsage::Vertex,
           BufferStorage storage = BufferStorage::Device);

    // Adopts the memory where canAdoptMemory(device), else copies it.
    Buffer(Device& device,
           ExternalMemory memory,
           BufferUsage usage = BufferUsage::Storage);

    // True on Metal only. Where true, memory the driver declines yields an
    // invalid Buffer rather than a copy.
    static bool canAdoptMemory(const Device& device);

    static std::int64_t memoryPageSize();
    static bool isPageAligned(const ExternalMemory& memory);

    std::int64_t size() const;
    bool isValid() const;

    // Valid once the command buffer that wrote it, or the Frame that recorded a
    // CPU write, has committed. Clamped to the buffer's end. A Streaming buffer
    // reads its newest update, slowly on D3D12.
    void read(void* dst, std::int64_t bytes, std::int64_t offset = 0) const;

    // Ordered after all work already submitted to the device; may wait for it.
    // Clamped to the buffer's end.
    void update(const void* data, std::int64_t bytes, std::int64_t offset = 0);

    // update() without the wait: the caller guarantees no submitted GPU work
    // still reads or writes these bytes.
    void updateUnordered(const void* data,
                         std::int64_t bytes,
                         std::int64_t offset = 0);

    void* nativeBuffer() const;

    // Null on Metal.
    void* nativeReadView() const;
    void* nativeWriteView() const;

private:
    struct Native;
    Pimpl<Native> impl;

    // Each backend defines these; Buffer.cpp checks the thread and clamps the
    // range, so the caller's bytes are non-empty and, placed at offset, inside
    // the buffer by the time they run.
    static Pimpl<Native> makeNative(Device& device,
                                    const void* data,
                                    std::int64_t bytes,
                                    BufferUsage usage,
                                    BufferStorage storage);
    static Pimpl<Native>
        adoptNative(Device& device, ExternalMemory memory, BufferUsage usage);
    static Pimpl<Native>
        copyNative(Device& device, ExternalMemory memory, BufferUsage usage);

    Device* owningDevice() const;
    void readNative(Span<std::uint8_t> dst, std::int64_t offset) const;
    void writeOrdered(Span<const std::uint8_t> data, std::int64_t offset);
    void writeUnordered(Span<const std::uint8_t> data, std::int64_t offset);
};

// Does not own the buffer. A storage-buffer bind needs offset to be a multiple
// of Device::storageBufferOffsetAlignment().
struct BufferRange
{
    const Buffer* buffer = nullptr;
    std::int64_t offset = 0;
    std::int64_t bytes = 0;

    static BufferRange of(const Buffer& whole);

    bool isValid() const;
};
} // namespace eacp::GPU
