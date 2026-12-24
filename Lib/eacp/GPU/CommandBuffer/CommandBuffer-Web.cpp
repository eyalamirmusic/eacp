#include "CommandBuffer.h"
#include "CommandBufferState.h"

#include "../Device/Device.h"
#include "../Timing/PassTimestamps-Web.h"
#include "../WebGPU/WebGPUContext.h"

#include <algorithm>
#include <memory>

namespace eacp::GPU
{
struct CommandBuffer::Native : State
{
    explicit Native(Device& deviceToUse)
        : State(deviceToUse)
        , context(getWebGPUContext(deviceToUse))
        , recording(context.beginRecording())
    {
    }

    bool canRecord() const
    {
        return recording != nullptr && !committed && !recording->passOpen;
    }

    WebGPUContext& context;
    OwningPointer<WebGPURecording> recording;
    std::shared_ptr<bool> completed = std::make_shared<bool>(false);
};

CommandBuffer::CommandBuffer(Device& device)
    : impl(device)
{
}

ComputePass CommandBuffer::beginCompute(std::string_view label, DispatchOrder order)
{
    impl->device->assertOwningThread();

    if (!impl->canRecord())
        return ComputePass(nullptr, order);

    auto descriptor = wgpu::ComputePassDescriptor {};
    descriptor.label = wgpu::StringView {label.data(), label.size()};

    const auto timedPass =
        impl->timer.beginPass(label, *impl->device, impl->recording.get());
    auto timestamps = WebGPUPassTimestamps {};
    timestamps.attach(descriptor, impl->timer.nativeSamples(), timedPass);

    auto* encoder = new WebGPUComputeEncoder {
        &impl->context,
        impl->recording.get(),
        impl->recording->encoder.BeginComputePass(&descriptor)};

    impl->recording->passOpen = true;
    return ComputePass(encoder, order);
}

void CommandBuffer::fill(const BufferRange& range, std::uint8_t value)
{
    if (!impl->canRecord() || !range.isValid() || range.bytes <= 0
        || range.offset < 0 || range.offset >= range.buffer->size()
        || range.offset % 4 != 0)
        return;

    auto* data = static_cast<WebGPUBufferData*>(range.buffer->nativeBuffer());

    if (data == nullptr || data->buffer == nullptr)
        return;

    const auto offset = static_cast<std::uint64_t>(range.offset);
    const auto available = data->size - offset;
    const auto length = std::min(static_cast<std::uint64_t>(range.bytes), available)
                        & ~std::uint64_t {3};

    if (length == 0)
        return;

    if (value == 0)
    {
        impl->recording->encoder.ClearBuffer(data->buffer, offset, length);
        return;
    }

    auto descriptor = wgpu::BufferDescriptor {};
    descriptor.size = length;
    descriptor.usage = wgpu::BufferUsage::CopySrc;
    descriptor.mappedAtCreation = true;

    auto pattern = impl->context.getDevice().CreateBuffer(&descriptor);
    auto* bytes =
        static_cast<std::uint8_t*>(pattern.GetMappedRange(0, toHostSize(length)));

    if (bytes != nullptr)
        std::fill(bytes, bytes + length, value);

    pattern.Unmap();
    impl->recording->encoder.CopyBufferToBuffer(
        pattern, 0, data->buffer, offset, length);
}

CommandBuffer::State& CommandBuffer::state()
{
    return *impl.get();
}

void CommandBuffer::endAndSubmit(Callback onCompleted)
{
    impl->timer.endRecording(impl->recording.get());
    impl->context.submit(*impl->recording);
    impl->timer.noteSubmitted(0);

    auto done = impl->completed;
    impl->context.getQueue().OnSubmittedWorkDone(
        wgpu::CallbackMode::AllowSpontaneous,
        [done, onCompleted = std::move(onCompleted)](wgpu::QueueWorkDoneStatus,
                                                     wgpu::StringView)
        {
            *done = true;

            if (onCompleted)
                onCompleted();
        });
}

void CommandBuffer::waitUntilCompleted()
{
    if (!*impl->completed)
        impl->context.waitIdle();
}

bool CommandBuffer::isComplete() const
{
    return impl->committed && *impl->completed;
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
    return impl->recording != nullptr;
}

void* CommandBuffer::nativeRecording() const
{
    return impl->committed ? nullptr : impl->recording.get();
}
} // namespace eacp::GPU
