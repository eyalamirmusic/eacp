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
constexpr auto everyWebGPUBufferUsage =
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

    void flushStaged() const
    {
        if (staged != nullptr)
            context.flushStaged(*staged);
    }

    void writeUnordered(const void* data, Range<std::int64_t> range)
    {
        if (staged == nullptr)
        {
            write(data, range);
            return;
        }

        context.stageWrite(*staged,
                           data,
                           static_cast<std::uint64_t>(range.length),
                           static_cast<std::uint64_t>(range.start));
    }

    void writeOrdered(const void* data, Range<std::int64_t> range)
    {
        flushStaged();
        write(data, range);
    }

    void create(const void* data, std::int64_t byteCount)
    {
        bufferData.size = static_cast<std::uint64_t>(byteCount > 0 ? byteCount : 0);

        if (!context.isValid() || bufferData.size == 0)
            return;

        auto descriptor = wgpu::BufferDescriptor {};
        descriptor.size = alignTo(bufferData.size, 4);
        descriptor.usage = everyWebGPUBufferUsage;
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

    void write(const void* data, Range<std::int64_t> range)
    {
        const auto offset = static_cast<std::uint64_t>(range.start);
        const auto count = static_cast<std::uint64_t>(range.length);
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

    // Bytes [from, to) of the word at `word`.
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
    mutable WebGPUBufferData bufferData;

    // Null unless BufferStorage::Streaming.
    std::unique_ptr<WebGPUStagedBuffer> staged;
};

Pimpl<Buffer::Native> Buffer::makeNative(Device& device,
                                         const void* data,
                                         std::int64_t bytes,
                                         BufferUsage,
                                         BufferStorage storage)
{
    return {device, data, bytes, storage};
}

Pimpl<Buffer::Native>
    Buffer::adoptNative(Device& device, ExternalMemory memory, BufferUsage usage)
{
    return copyNative(device, std::move(memory), usage);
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

Device* Buffer::owningDevice() const
{
    return impl->owner;
}

void Buffer::readNative(void* dst, Range<std::int64_t> range) const
{
    impl->readInto(dst,
                   static_cast<std::uint64_t>(range.start),
                   static_cast<std::uint64_t>(range.length));
}

void Buffer::writeOrdered(const void* data, Range<std::int64_t> range)
{
    impl->writeOrdered(data, range);
}

void Buffer::writeUnordered(const void* data, Range<std::int64_t> range)
{
    impl->writeUnordered(data, range);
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
