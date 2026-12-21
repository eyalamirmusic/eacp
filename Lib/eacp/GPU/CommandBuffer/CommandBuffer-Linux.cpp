#include "CommandBuffer.h"
#include "CommandBufferState.h"

#include "../Device/Device.h"
#include "../Timing/TimestampQueries.h"
#include "../Vulkan/VulkanTypes.h"

namespace eacp::GPU
{
struct CommandBuffer::Native : State
{
    explicit Native(Device& deviceToUse)
        : State(deviceToUse)
        , context(getVulkanContext(deviceToUse))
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

    void timePass(VulkanComputeEncoder& encoder, std::string_view label)
    {
        const auto pass = timer.beginPass(label, *device, commands->buffer);

        if (pass < 0)
            return;

        auto queryPool = static_cast<VkQueryPool>(timer.nativeSamples());

        if (queryPool == VK_NULL_HANDLE)
            return;

        vkCmdWriteTimestamp2(
            commands->buffer,
            VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
            queryPool,
            static_cast<std::uint32_t>(TimestampQueries::passStart(pass)));

        encoder.queryPool = queryPool;
        encoder.endQuery = TimestampQueries::passEnd(pass);
    }

    VulkanContext& context;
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

    auto* encoder = new VulkanComputeEncoder {impl->commands};
    impl->timePass(*encoder, label);

    return ComputePass(encoder, order);
}

void CommandBuffer::fill(const BufferRange& range, std::uint8_t value)
{
    if (impl->commands == nullptr || impl->committed || !range.isValid()
        || range.bytes <= 0 || range.offset < 0
        || range.offset >= range.buffer->size())
        return;

    auto* data = static_cast<VulkanBufferData*>(range.buffer->nativeBuffer());

    if (data == nullptr || data->buffer == VK_NULL_HANDLE)
        return;

    const auto offset = static_cast<VkDeviceSize>(range.offset);

    if (offset % 4 != 0)
        return;

    const auto available = data->size - static_cast<std::size_t>(range.offset);
    const auto wanted = static_cast<std::size_t>(range.bytes);
    const auto length = (wanted < available ? wanted : available) & ~std::size_t {3};

    if (length == 0)
        return;

    transitionForUse(*impl->commands, *data, bufferTransferWrite);

    const auto word = static_cast<std::uint32_t>(value);

    vkCmdFillBuffer(impl->commands->buffer,
                    data->buffer,
                    offset,
                    static_cast<VkDeviceSize>(length),
                    word | (word << 8) | (word << 16) | (word << 24));
}

CommandBuffer::State& CommandBuffer::state()
{
    return *impl.get();
}

void CommandBuffer::endAndSubmit(Callback onCompleted)
{
    impl->close();
    impl->timer.endRecording(impl->commands->buffer);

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
