#include "Buffer.h"

#include "../Device/Device.h"
#include "../WebGPU/WebGPUContext.h"

#include <eacp/Core/Utils/Logging.h>

#include <cstring>
#include <memory>

namespace eacp::GPU
{
namespace
{
// WebGPU refuses a buffer bound any way it was not created for, and nothing
// above this layer promises a Vertex buffer is never read by a kernel.
constexpr auto webgpuBufferUsage =
    wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst
    | wgpu::BufferUsage::Vertex | wgpu::BufferUsage::Index
    | wgpu::BufferUsage::Storage | wgpu::BufferUsage::Indirect;
} // namespace

struct Buffer::Native
{
    Native(Device& device,
           const void* data,
           std::int64_t byteCount,
           BufferStorage storage = BufferStorage::Device)
        : context(getWebGPUContext(device))
        , owner(&device)
    {
        create(data, byteCount);

        // A streaming buffer is rewritten piece by piece every frame; its
        // pieces are gathered and written once, before the next submit.
        if (storage == BufferStorage::Streaming && bufferData.buffer != nullptr)
        {
            staged = std::make_unique<WebGPUStagedBuffer>();
            staged->buffer = bufferData.buffer;
            staged->size = bufferData.size;
        }
    }

    ~Native()
    {
        if (staged != nullptr)
            context.forgetStaged(*staged);
    }

    // Hands this buffer's gathered writes to the queue, ahead of a write or a
    // read that has to come after them.
    void flushStaged() const
    {
        if (staged != nullptr)
            context.flushStaged(*staged);
    }

    // An unordered write to a streaming buffer is gathered; any other goes to
    // the queue now, after what was gathered, which it may overlap.
    void writeUnordered(const void* data, std::int64_t byteCount, std::int64_t byteOffset)
    {
        if (staged == nullptr || data == nullptr || byteCount <= 0 || byteOffset < 0)
        {
            write(data, byteCount, byteOffset);
            return;
        }

        context.stageWrite(*staged,
                           data,
                           static_cast<std::uint64_t>(byteCount),
                           static_cast<std::uint64_t>(byteOffset));
    }

    void writeOrdered(const void* data, std::int64_t byteCount, std::int64_t byteOffset)
    {
        flushStaged();
        write(data, byteCount, byteOffset);
    }

    void create(const void* data, std::int64_t byteCount)
    {
        bufferData.size = static_cast<std::uint64_t>(byteCount > 0 ? byteCount : 0);

        if (!context.isValid() || bufferData.size == 0)
            return;

        auto descriptor = wgpu::BufferDescriptor {};
        descriptor.size = alignTo(bufferData.size, 4);
        descriptor.usage = webgpuBufferUsage;
        descriptor.mappedAtCreation = true;

        bufferData.buffer = context.getDevice().CreateBuffer(&descriptor);

        if (bufferData.buffer == nullptr)
            return;

        const auto mappedSize = toHostSize(descriptor.size);
        auto* mapped = bufferData.buffer.GetMappedRange(0, mappedSize);

        if (mapped != nullptr)
        {
            std::memset(mapped, 0, mappedSize);

            if (data != nullptr)
                std::memcpy(mapped, data, toHostSize(bufferData.size));
        }

        bufferData.buffer.Unmap();
    }

    // queue.writeBuffer takes whole words, so the whole words of the range go
    // through it, and a word the range only partly covers - at most one at
    // each end - is edited on the GPU, keeping the bytes beside the range
    // without reading them back.
    void write(const void* data, std::int64_t byteCount, std::int64_t byteOffset)
    {
        if (bufferData.buffer == nullptr || data == nullptr || byteCount <= 0
            || byteOffset < 0 || (std::uint64_t) byteOffset >= bufferData.size)
            return;

        const auto offset = static_cast<std::uint64_t>(byteOffset);
        const auto available = bufferData.size - offset;
        const auto count =
            std::min(static_cast<std::uint64_t>(byteCount), available);
        const auto end = offset + count;
        const auto* bytes = static_cast<const std::uint8_t*>(data);

        const auto firstWhole = alignTo(offset, 4);
        const auto lastWhole = end / 4 * 4;

        if (firstWhole < lastWhole)
            context.getQueue().WriteBuffer(bufferData.buffer,
                                           firstWhole,
                                           bytes + (firstWhole - offset),
                                           toHostSize(lastWhole - firstWhole));

        const auto headWord = offset / 4 * 4;

        if (headWord != offset)
            writePartOfWord(
                headWord, offset, std::min(end, headWord + 4), bytes, offset);

        if (lastWhole != end && (lastWhole != headWord || headWord == offset))
            writePartOfWord(
                lastWhole, std::max(offset, lastWhole), end, bytes, offset);
    }

    // Bytes [from, to) of the word at `word`, taken from the caller's range,
    // which starts at `rangeStart`.
    void writePartOfWord(std::uint64_t word,
                         std::uint64_t from,
                         std::uint64_t to,
                         const std::uint8_t* range,
                         std::uint64_t rangeStart)
    {
        auto mask = std::uint32_t {0};
        auto bits = std::uint32_t {0};

        for (auto at = from; at < to; ++at)
        {
            const auto shift = static_cast<std::uint32_t>((at - word) * 8);
            mask |= 0xFFu << shift;
            bits |= static_cast<std::uint32_t>(range[at - rangeStart]) << shift;
        }

        context.writeWordBytes(bufferData.buffer, word, mask, bits);
    }

    // A copy into a mappable staging buffer, submitted behind everything
    // already on the queue, then mapped once the GPU is done with it.
    bool readInto(void* dst, std::uint64_t offset, std::uint64_t count) const
    {
        if (!webgpuCanWait())
        {
            webgpuLogReadbackRefused();
            return false;
        }

        flushStaged();

        const auto start = offset / 4 * 4;
        const auto length = alignTo(offset + count, 4) - start;

        auto descriptor = wgpu::BufferDescriptor {};
        descriptor.size = length;
        descriptor.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst;
        auto staging = context.getDevice().CreateBuffer(&descriptor);

        auto encoder = context.getDevice().CreateCommandEncoder();
        encoder.CopyBufferToBuffer(bufferData.buffer, start, staging, 0, length);
        auto commands = encoder.Finish();
        context.getQueue().Submit(1, &commands);

        auto done = false;
        auto mapped = false;

        staging.MapAsync(wgpu::MapMode::Read,
                         0,
                         toHostSize(length),
                         wgpu::CallbackMode::AllowSpontaneous,
                         [&](wgpu::MapAsyncStatus status, wgpu::StringView)
                         {
                             mapped = status == wgpu::MapAsyncStatus::Success;
                             webgpuWake(done);
                         });

        webgpuWaitUntil(done);

        if (!mapped)
            return false;

        const auto* bytes = static_cast<const std::uint8_t*>(
            staging.GetConstMappedRange(0, toHostSize(length)));

        if (bytes != nullptr)
            std::memcpy(dst, bytes + (offset - start), toHostSize(count));

        staging.Unmap();
        staging.Destroy();
        return bytes != nullptr;
    }

    WebGPUContext& context;
    Device* owner = nullptr;

    // Released rather than destroyed with the Buffer: a recording not yet
    // submitted may still name it, and the page frees it once nothing does.
    mutable WebGPUBufferData bufferData;

    // A streaming buffer's gathered writes; null for any other.
    std::unique_ptr<WebGPUStagedBuffer> staged;
};

Buffer::Buffer(Device& device,
               const void* data,
               std::int64_t bytes,
               BufferUsage,
               BufferStorage storage)
    : impl(device, data, bytes, storage)
{
    if (isValid())
        device.noteBufferCreated();
}

// WebGPU cannot adopt memory the page owns, so the bytes are copied into a
// buffer of its own and released at once - see ExternalMemory.
Buffer::Buffer(Device& device, ExternalMemory memory, BufferUsage usage)
    : Buffer(device,
             isPageAligned(memory) ? memory.bytes : nullptr,
             isPageAligned(memory) ? memory.byteCount : 0,
             usage)
{
    memory.onReleased();
}

bool Buffer::canAdoptMemory(const Device&)
{
    return false;
}

std::int64_t Buffer::memoryPageSize()
{
    return 65536;
}

std::int64_t Buffer::size() const
{
    return static_cast<std::int64_t>(impl->bufferData.size);
}

bool Buffer::isValid() const
{
    return impl->bufferData.buffer != nullptr;
}

void Buffer::read(void* dst, std::int64_t byteCount, std::int64_t byteOffset) const
{
    if (impl->owner != nullptr)
        impl->owner->assertOwningThread();

    if (impl->bufferData.buffer == nullptr || dst == nullptr || byteCount <= 0
        || byteOffset < 0 || (std::uint64_t) byteOffset >= impl->bufferData.size)
        return;

    const auto offset = static_cast<std::uint64_t>(byteOffset);
    const auto available = impl->bufferData.size - offset;
    const auto count = std::min(static_cast<std::uint64_t>(byteCount), available);

    impl->readInto(dst, offset, count);
}

// queue.writeBuffer lands ahead of every command buffer submitted after it, so
// the queue is the ordering on both paths.
void Buffer::update(const void* data,
                    std::int64_t byteCount,
                    std::int64_t byteOffset)
{
    if (impl->owner != nullptr)
        impl->owner->assertOwningThread();

    impl->writeOrdered(data, byteCount, byteOffset);
}

// A streaming buffer's writes are gathered and reach the queue in one piece
// before the next submit (WebGPUContext::flushStagedWrites): the commands
// recorded meanwhile, which are what reads them, are not on the queue yet.
void Buffer::updateUnordered(const void* data,
                             std::int64_t byteCount,
                             std::int64_t byteOffset)
{
    if (impl->owner != nullptr)
        impl->owner->assertOwningThread();

    impl->writeUnordered(data, byteCount, byteOffset);
}

void* Buffer::nativeBuffer() const
{
    return &impl->bufferData;
}

void* Buffer::nativeReadView() const
{
    return &impl->bufferData;
}

void* Buffer::nativeWriteView() const
{
    return &impl->bufferData;
}
} // namespace eacp::GPU
