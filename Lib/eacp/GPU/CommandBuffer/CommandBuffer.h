#pragma once

#include "../Common.h"

#include "../Frame/ComputePass.h"
#include "Copy.h"
#include "../RayTracing/AccelerationStructure.h"
#include "../Timing/FrameTimings.h"

#include <eacp/Core/Threads/Async.h>

#include <cstdint>
#include <string_view>

namespace eacp::GPU
{
class Device;

// Off-screen work with no drawable to present. Create via
// Device::makeCommandBuffer.
class CommandBuffer
{
public:
    explicit CommandBuffer(Device& device);

    CommandBuffer(const CommandBuffer&) = delete;
    CommandBuffer& operator=(const CommandBuffer&) = delete;

    // Only a labelled pass is timed. DispatchOrder::Concurrent leaves ordering
    // between dependent dispatches to ComputePass::barrier().
    ComputePass beginCompute(std::string_view label = {},
                             DispatchOrder order = DispatchOrder::Serial);

    // No pass may be open. Offset and length are multiples of four; the length
    // is clamped to the buffer's end.
    void fill(const BufferRange& range, std::uint8_t value = 0);

    void fill(const Buffer& buffer, std::uint8_t value = 0);

    // Copies run in order with the passes and need no pass open. A copy that
    // does not fit both resources is refused with a trace. Source and
    // destination must be two resources. Texture copies need one format; a
    // compressed texture copies whole levels only.
    void copy(const Texture& source, const Texture& destination);
    void copy(const Texture& source,
              const Texture& destination,
              const TextureCopyRegion& region);

    // Offsets and length are multiples of four.
    void copy(const Buffer& source, const Buffer& destination);
    void copy(const Buffer& source,
              const Buffer& destination,
              std::int64_t sourceOffset,
              std::int64_t destinationOffset,
              std::int64_t bytes);

    // One level of one slice of an uncompressed texture.
    void copy(const Buffer& source,
              const Texture& destination,
              const BufferTextureCopy& layout = {});
    void copy(const Texture& source,
              const Buffer& destination,
              const BufferTextureCopy& layout = {});

    // Builds every level below 0 from level 0, in order with the passes. No
    // pass may be open; a format Device::supportsMipGeneration refuses is
    // refused with a trace.
    void generateMipmaps(const Texture& texture);

    // No pass may be open; in order with the passes either side.
    void build(BottomLevelAccelerationStructure& structure);
    void refit(BottomLevelAccelerationStructure& structure);
    void build(TopLevelAccelerationStructure& structure,
               std::span<const AccelerationStructureInstance> instances);
    void refit(TopLevelAccelerationStructure& structure,
               std::span<const AccelerationStructureInstance> instances);

    // Blocks until the GPU finishes.
    void commit();

    // Returns without waiting; pair with wait() or isComplete().
    void submit();

    // Waits for this command buffer's work only. A no-op before a commit.
    void wait();

    bool isComplete() const;

    // Waits for this command buffer only, not the newest submission. Clamped
    // to the buffer's end.
    void read(const Buffer& buffer,
              void* dst,
              std::int64_t bytes,
              std::int64_t offset = 0);

    // Waits for this command buffer only, then writes; lands before anything
    // encoded next. Clamped to the buffer's end.
    void update(Buffer& buffer,
                const void* data,
                std::int64_t bytes,
                std::int64_t offset = 0);

    // Resolves on the main thread once the GPU has finished. A second commit of
    // any kind does nothing.
    Threads::Async<void> commitAsync();

    // Empty until the work has finished, and when no pass was labelled.
    const FrameTimings& timings();

    // False means the per-pass breakdown will be empty. Answerable once a
    // labelled pass has begun.
    bool supportsPassTimings() const;

    bool isValid() const;

private:
    struct State;
    State& state();

    bool submitOnce(Callback onCompleted);
    void endAndSubmit(Callback onCompleted);
    void waitUntilCompleted();

    void* nativeRecording() const;

    void recordStructure(BottomLevelAccelerationStructure& structure, bool refit);
    void recordStructure(TopLevelAccelerationStructure& structure,
                         std::span<const AccelerationStructureInstance> instances,
                         bool refit);

    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::GPU
