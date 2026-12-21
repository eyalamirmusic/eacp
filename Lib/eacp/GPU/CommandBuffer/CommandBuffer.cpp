#include "CommandBuffer.h"
#include "CommandBufferState.h"

#include "CopyRecorder.h"
#include "../Device/Device.h"
#include "../RayTracing/AccelerationStructureRecorder.h"
#include "../RayTracing/ComputeAccelerationStructure.h"

namespace eacp::GPU
{
void CommandBuffer::submit()
{
    submitOnce({});
}

void CommandBuffer::commit()
{
    submit();
    wait();
}

Threads::Async<void> CommandBuffer::commitAsync()
{
    auto promise = Threads::AsyncPromise<void> {};

    if (!submitOnce([promise] { promise.resolve(); }))
        promise.resolve();

    return promise.get();
}

void CommandBuffer::wait()
{
    state().device->assertOwningThread();

    if (state().committed)
        waitUntilCompleted();
}

const FrameTimings& CommandBuffer::timings()
{
    return state().timer.timings(*state().device);
}

bool CommandBuffer::submitOnce(Callback onCompleted)
{
    auto& shared = state();
    shared.device->assertOwningThread();

    if (!isValid() || shared.committed)
        return false;

    shared.committed = true;
    endAndSubmit(std::move(onCompleted));
    return true;
}

void CommandBuffer::fill(const Buffer& buffer, std::uint8_t value)
{
    fill(BufferRange::of(buffer), value);
}

void CommandBuffer::update(Buffer& buffer,
                           const void* data,
                           std::int64_t bytes,
                           std::int64_t offset)
{
    wait();
    buffer.updateUnordered(data, bytes, offset);
}

void CommandBuffer::copy(const Texture& source, const Texture& destination)
{
    for (const auto& plan: planWholeTextureCopy(source, destination))
        recordCopy(nativeRecording(), plan);
}

void CommandBuffer::copy(const Texture& source,
                         const Texture& destination,
                         const TextureCopyRegion& region)
{
    if (auto plan = planTextureCopy(source, destination, region))
        recordCopy(nativeRecording(), *plan);
}

void CommandBuffer::copy(const Buffer& source, const Buffer& destination)
{
    copy(source, destination, 0, 0, source.size());
}

void CommandBuffer::copy(const Buffer& source,
                         const Buffer& destination,
                         std::int64_t sourceOffset,
                         std::int64_t destinationOffset,
                         std::int64_t bytes)
{
    if (auto plan = planBufferCopy(
            source, destination, sourceOffset, destinationOffset, bytes))
        recordCopy(nativeRecording(), *plan);
}

void CommandBuffer::copy(const Buffer& source,
                         const Texture& destination,
                         const BufferTextureCopy& layout)
{
    if (auto plan = planBufferTextureCopy(source, destination, layout))
        recordCopyToTexture(nativeRecording(), *plan);
}

void CommandBuffer::copy(const Texture& source,
                         const Buffer& destination,
                         const BufferTextureCopy& layout)
{
    if (auto plan = planBufferTextureCopy(destination, source, layout))
        recordCopyToBuffer(nativeRecording(), *plan);
}

void CommandBuffer::generateMipmaps(const Texture& texture)
{
    if (planMipGeneration(texture))
        recordMipGeneration(nativeRecording(), texture);
}

void CommandBuffer::build(BottomLevelAccelerationStructure& structure)
{
    if (canBuild(structure))
        recordStructure(structure, false);
}

void CommandBuffer::refit(BottomLevelAccelerationStructure& structure)
{
    if (canRefit(structure))
        recordStructure(structure, true);
}

void CommandBuffer::build(TopLevelAccelerationStructure& structure,
                          std::span<const AccelerationStructureInstance> instances)
{
    if (canBuild(structure, instances))
        recordStructure(structure, instances, false);
}

void CommandBuffer::refit(TopLevelAccelerationStructure& structure,
                          std::span<const AccelerationStructureInstance> instances)
{
    if (canRefit(structure, instances))
        recordStructure(structure, instances, true);
}

void CommandBuffer::recordStructure(BottomLevelAccelerationStructure& structure,
                                    bool refit)
{
    if (structure.computeFallback() != nullptr)
        recordComputeBuild(*this, structure, refit);
    else
        recordBuild(nativeRecording(), structure, refit);
}

void CommandBuffer::recordStructure(
    TopLevelAccelerationStructure& structure,
    std::span<const AccelerationStructureInstance> instances,
    bool refit)
{
    if (structure.computeFallback() != nullptr)
        recordComputeBuild(*this, structure, instances, refit);
    else
        recordBuild(nativeRecording(), structure, instances, refit);
}
} // namespace eacp::GPU
