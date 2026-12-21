#include "Buffer.h"
#include "BufferBytes.h"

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

    void writeUnordered(Span<const std::uint8_t> data, std::int64_t offset)
    {
        if (staged == nullptr)
        {
            write(data, offset);
            return;
        }

        context.stageWrite(*staged,
                           data.data(),
                           data.getSize(),
                           static_cast<std::uint64_t>(offset));
    }

    void writeOrdered(Span<const std::uint8_t> data, std::int64_t offset)
    {
        flushStaged();
        write(data, offset);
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

    void write(Span<const std::uint8_t> data, std::int64_t start)
    {
        const auto offset = static_cast<std::uint64_t>(start);
        const auto end = offset + data.getSize();

        const auto firstWhole = alignTo(offset, 4);
        const auto lastWhole = end / 4 * 4;

        if (firstWhole < lastWhole)
        {
            const auto whole =
                data.subspan(firstWhole - offset, lastWhole - firstWhole);
            context.getQueue().WriteBuffer(
                bufferData.buffer, firstWhole, whole.data(), whole.getSize());
        }

        const auto headWord = offset / 4 * 4;

        if (headWord != offset)
            writePartOfWord(
                headWord, offset, std::min(end, headWord + 4), data, offset);

        if (lastWhole != end && (lastWhole != headWord || headWord == offset))
            writePartOfWord(
                lastWhole, std::max(offset, lastWhole), end, data, offset);
    }

    // Bytes [from, to) of the word at `word`.
    void writePartOfWord(std::uint64_t word,
                         std::uint64_t from,
                         std::uint64_t to,
                         Span<const std::uint8_t> range,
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

    bool readInto(Span<std::uint8_t> dst, std::uint64_t offset) const
    {
        const auto count = static_cast<std::uint64_t>(dst.getSize());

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
        {
            const auto mappedRange = Span {bytes, toHostSize(length)};
            copyBytes(dst, mappedRange.subspan(offset - start, dst.getSize()));
        }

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

void Buffer::readNative(Span<std::uint8_t> dst, std::int64_t offset) const
{
    impl->readInto(dst, static_cast<std::uint64_t>(offset));
}

void Buffer::writeOrdered(Span<const std::uint8_t> data, std::int64_t offset)
{
    impl->writeOrdered(data, offset);
}

void Buffer::writeUnordered(Span<const std::uint8_t> data, std::int64_t offset)
{
    impl->writeUnordered(data, offset);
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
