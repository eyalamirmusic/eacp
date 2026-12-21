#include <eacp/Core/Utils/WinInclude.h>

#include "CommandBuffer.h"
#include "CommandBufferState.h"

#include "../Device/Device.h"
#include "../Timing/TimestampQueries.h"
#include "../Windows/D3D12Types.h"

#include <cstring>

namespace eacp::GPU
{
namespace
{
constexpr std::size_t fillPatternBytes = 64 * 1024;
} // namespace

struct CommandBuffer::Native : State
{
    explicit Native(Device& deviceToUse)
        : State(deviceToUse)
        , context(getD3D12Context(deviceToUse))
    {
        if (context.isValid())
            open(context.acquire());
    }

    ~Native()
    {
        close();

        if (commands != nullptr && !committed)
            context.discard(commands);
    }

    void open(CommandContext* commandsToUse)
    {
        commands = commandsToUse;

        if (commands != nullptr)
            context.setOpenRecording(commands);
    }

    void close()
    {
        if (commands != nullptr && context.getOpenRecording() == commands)
            context.setOpenRecording(nullptr);
    }

    D3D12Context& context;
    CommandContext* commands = nullptr;
    std::uint64_t completionValue = 0;
};

CommandBuffer::CommandBuffer(Device& device)
    : impl(device)
{
}

ComputePass CommandBuffer::beginCompute(std::string_view label, DispatchOrder order)
{
    impl->device->assertOwningThread();

    if (impl->commands == nullptr || impl->committed)
        return ComputePass(nullptr, order);

    auto* list = impl->commands->list.get();

    bindComputeRootState(impl->context, list);

    auto* encoder = new D3D12ComputeEncoder {impl->commands};

    const auto pass = impl->timer.beginPass(label, *impl->device, list);

    if (pass >= 0)
    {
        if (auto* heap = static_cast<ID3D12QueryHeap*>(impl->timer.nativeSamples()))
        {
            list->EndQuery(heap,
                           D3D12_QUERY_TYPE_TIMESTAMP,
                           static_cast<UINT>(TimestampQueries::passStart(pass)));

            encoder->queryHeap = heap;
            encoder->endQuery = TimestampQueries::passEnd(pass);
        }
    }

    return ComputePass(encoder, order);
}

void CommandBuffer::fill(const BufferRange& range, std::uint8_t value)
{
    if (impl->commands == nullptr || impl->committed || !range.isValid()
        || range.bytes <= 0 || range.offset < 0
        || range.offset >= range.buffer->size())
        return;

    auto* data = static_cast<D3D12BufferData*>(range.buffer->nativeBuffer());

    if (data == nullptr || data->resource == nullptr || data->uploadHeap)
        return;

    const auto available = (std::size_t) (range.buffer->size() - range.offset);
    const auto length = (std::size_t) range.bytes < available
                            ? (std::size_t) range.bytes
                            : available;

    auto& commands = *impl->commands;
    const auto patternBytes = length < fillPatternBytes ? length : fillPatternBytes;

    auto pattern = impl->context.allocateUpload(commands, patternBytes);

    if (!pattern.isValid())
        return;

    std::memset(pattern.mapped, value, patternBytes);

    transitionForUse(commands, *data, D3D12_RESOURCE_STATE_COPY_DEST);

    for (std::size_t written = 0; written < length; written += patternBytes)
    {
        const auto remaining = length - written;
        const auto step = remaining < patternBytes ? remaining : patternBytes;

        commands.list->CopyBufferRegion(data->resource.get(),
                                        static_cast<UINT64>(range.offset) + written,
                                        pattern.resource,
                                        pattern.offset,
                                        step);
    }
}

CommandBuffer::State& CommandBuffer::state()
{
    return *impl.get();
}

void CommandBuffer::endAndSubmit(Callback onCompleted)
{
    impl->close();
    impl->timer.endRecording(impl->commands->list.get());

    impl->completionValue = impl->context.submit(impl->commands);
    impl->timer.noteSubmitted(impl->completionValue);

    if (onCompleted)
        impl->context.notifyWhenCompleted(impl->completionValue,
                                          std::move(onCompleted));
}

void CommandBuffer::waitUntilCompleted()
{
    impl->context.waitFor(impl->completionValue);
}

bool CommandBuffer::isComplete() const
{
    return impl->committed && impl->context.hasCompleted(impl->completionValue);
}

void CommandBuffer::read(const Buffer& buffer,
                         void* dst,
                         std::int64_t bytes,
                         std::int64_t offset)
{
    wait();
    buffer.read(dst, bytes, offset);
}

bool CommandBuffer::supportsPassTimings() const
{
    return impl->timer.isSupported();
}

bool CommandBuffer::isValid() const
{
    return impl->commands != nullptr;
}

void* CommandBuffer::nativeRecording() const
{
    return impl->committed ? nullptr : impl->commands;
}
} // namespace eacp::GPU
