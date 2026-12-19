#include <eacp/Core/Utils/WinInclude.h>

#include "Buffer.h"

#include "../Device/Device.h"
#include "../Windows/D3D12Types.h"

#include <cstring>

namespace eacp::GPU
{
namespace
{
D3D12_RESOURCE_FLAGS toResourceFlags(BufferUsage usage)
{
    if (usage == BufferUsage::Storage)
        return D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    return D3D12_RESOURCE_FLAG_NONE;
}

winrt::com_ptr<ID3D12Resource> makeDefaultBuffer(ID3D12Device* device,
                                                 std::size_t bytes,
                                                 D3D12_RESOURCE_FLAGS flags)
{
    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = bytes;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = flags;

    auto buffer = winrt::com_ptr<ID3D12Resource>();
    device->CreateCommittedResource(&heap,
                                    D3D12_HEAP_FLAG_NONE,
                                    &desc,
                                    D3D12_RESOURCE_STATE_COMMON,
                                    nullptr,
                                    __uuidof(ID3D12Resource),
                                    buffer.put_void());
    return buffer;
}
} // namespace

struct Buffer::Native
{
    Native(Device& device,
           const void* data,
           std::int64_t byteCount,
           BufferUsage usage,
           BufferStorage storage)
        : context(getD3D12Context(device))
        , owner(&device)
    {
        const auto bytes = (std::size_t) (byteCount > 0 ? byteCount : 0);

        bufferData.size = bytes;

        if (!context.isValid() || bytes == 0)
            return;

        flags = toResourceFlags(usage);
        capacity = bytes;

        if (storage == BufferStorage::Streaming && usage != BufferUsage::Storage)
            if (mapStreamingStorage(data, bytes))
                return;

        const auto contentsWillBeOverwritten = data != nullptr;

        if (contentsWillBeOverwritten)
            if (auto spare = context.takeDefaultBuffer(bytes, flags))
            {
                bufferData.resource = std::move(spare);
                capacity = bufferData.resource->GetDesc().Width;
            }

        if (bufferData.resource == nullptr)
            bufferData.resource =
                makeDefaultBuffer(context.getDevice(), bytes, flags);

        if (bufferData.resource != nullptr && data != nullptr && !stage(data, bytes))
            bufferData.resource = nullptr;
    }

    ~Native()
    {
        if (bufferData.uploadHeap)
        {
            context.deferRelease(std::move(bufferData.resource));
            return;
        }

        context.recycleDefaultBuffer(
            std::move(bufferData.resource), capacity, flags);
    }

    bool mapStreamingStorage(const void* data, std::size_t bytes)
    {
        auto resource = context.makeUploadBuffer(nullptr, bytes);

        if (resource == nullptr)
            return false;

        void* address = nullptr;
        const D3D12_RANGE noRead = {0, 0};

        if (FAILED(resource->Map(0, &noRead, &address)) || address == nullptr)
            return false;

        bufferData.resource = std::move(resource);
        bufferData.state = D3D12_RESOURCE_STATE_GENERIC_READ;
        bufferData.uploadHeap = true;
        mapped = static_cast<std::uint8_t*>(address);
        capacity = bytes;

        if (data != nullptr)
            std::memcpy(mapped, data, bytes);

        return true;
    }

    bool
        stage(const void* data, std::size_t bytes, std::size_t destinationOffset = 0)
    {
        if (bufferData.resource == nullptr)
            return false;

        auto* commands = context.getOpenRecording();
        auto ownsRecording = commands == nullptr;

        if (ownsRecording)
            commands = context.acquire();

        if (commands == nullptr)
            return false;

        auto copied = copyInto(*commands, data, bytes, destinationOffset);

        if (!ownsRecording)
            return copied;

        if (copied)
            context.submit(commands);
        else
            context.discard(commands);

        return copied;
    }

    bool copyInto(CommandContext& commands,
                  const void* data,
                  std::size_t bytes,
                  std::size_t destinationOffset)
    {
        auto source = context.allocateUpload(commands, bytes);

        if (!source.isValid())
            return false;

        std::memcpy(source.mapped, data, bytes);

        transitionForUse(commands, bufferData, D3D12_RESOURCE_STATE_COPY_DEST);
        commands.list->CopyBufferRegion(bufferData.resource.get(),
                                        destinationOffset,
                                        source.resource,
                                        source.offset,
                                        bytes);

        return true;
    }

    D3D12Context& context;

    void write(const void* data, std::int64_t byteCount, std::int64_t byteOffset)
    {
        if (bufferData.resource == nullptr || data == nullptr || byteCount <= 0
            || byteOffset < 0 || (std::size_t) byteOffset >= bufferData.size)
            return;

        if (!context.isValid())
            return;

        const auto offset = (std::size_t) byteOffset;
        const auto bytes = (std::size_t) byteCount;

        const auto available = bufferData.size - offset;
        const auto count = bytes < available ? bytes : available;

        if (mapped != nullptr)
        {
            std::memcpy(mapped + offset, data, count);
            return;
        }

        stage(data, count, offset);
    }

    Device* owner = nullptr;
    mutable D3D12BufferData bufferData;

    // The resource's real size; a recycled one may exceed what was asked for.
    std::size_t capacity = 0;
    D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;

    // Non-null for an upload-heap (Streaming) buffer.
    std::uint8_t* mapped = nullptr;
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
    SYSTEM_INFO info = {};
    GetSystemInfo(&info);

    return (std::int64_t) info.dwPageSize;
}

std::int64_t Buffer::size() const
{
    return (std::int64_t) impl->bufferData.size;
}

bool Buffer::isValid() const
{
    return impl->bufferData.resource != nullptr;
}

void Buffer::read(void* dst, std::int64_t byteCount, std::int64_t byteOffset) const
{
    if (impl->owner != nullptr)
        impl->owner->assertOwningThread();

    auto* source = impl->bufferData.resource.get();

    if (source == nullptr || byteCount <= 0 || byteOffset < 0
        || (std::size_t) byteOffset >= impl->bufferData.size)
        return;

    const auto offset = (std::size_t) byteOffset;
    const auto bytes = (std::size_t) byteCount;

    auto available = (std::size_t) impl->bufferData.size - offset;
    auto count = bytes < available ? bytes : available;

    if (impl->mapped != nullptr)
    {
        std::memcpy(dst, impl->mapped + offset, count);
        return;
    }

    auto& context = impl->context;
    auto* commands = context.acquire();

    if (commands == nullptr)
        return;

    auto* staging = context.acquireReadbackBuffer(*commands, count);

    if (staging == nullptr)
    {
        context.discard(commands);
        return;
    }

    transitionForUse(*commands, impl->bufferData, D3D12_RESOURCE_STATE_COPY_SOURCE);
    commands->list->CopyBufferRegion(staging, 0, source, offset, count);

    context.waitFor(context.submit(commands));

    void* mapped = nullptr;
    const D3D12_RANGE readRange = {0, count};

    if (SUCCEEDED(staging->Map(0, &readRange, &mapped)))
    {
        std::memcpy(dst, mapped, count);

        const D3D12_RANGE noWrite = {0, 0};
        staging->Unmap(0, &noWrite);
    }
}

void Buffer::update(const void* data,
                    std::int64_t byteCount,
                    std::int64_t byteOffset)
{
    if (impl->owner != nullptr)
        impl->owner->assertOwningThread();

    if (impl->mapped != nullptr && impl->context.isValid())
        impl->context.waitFor(impl->context.lastSubmitted());

    impl->write(data, byteCount, byteOffset);
}

void Buffer::updateUnordered(const void* data,
                             std::int64_t byteCount,
                             std::int64_t byteOffset)
{
    if (impl->owner != nullptr)
        impl->owner->assertOwningThread();

    impl->write(data, byteCount, byteOffset);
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
