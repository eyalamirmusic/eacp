#include "PreparedComputeCapture.h"

#include "../Codegen/ComputeBufferVisitor.h"
#include "../Device/Device.h"

#include <eacp/Core/Utils/Logging.h>

#include <algorithm>

namespace eacp::GPU
{
namespace
{
struct BufferBinding
{
    const BufferRange* member = nullptr;
    int slot = -1;
    BufferAccess access = BufferAccess::Read;
};

class BufferCollector final : public ComputeBufferVisitor
{
public:
    void onBuffer(const BufferRange& member, int slot, BufferAccess access) override
    {
        bindings.add({&member, slot, access});
    }

    Vector<BufferBinding> bindings;
};

bool isBufferOrUniform(const ShaderBinding& binding)
{
    return binding.kind == BindingKind::UniformBlock
           || binding.kind == BindingKind::StorageBuffer;
}

bool bindsOnlyBuffersAndUniforms(const ShaderReflection& reflection)
{
    return std::all_of(
        reflection.bindings.begin(), reflection.bindings.end(), isBufferOrUniform);
}

bool coversBytes(const BufferRange& range)
{
    return range.isValid() && range.offset >= 0 && range.bytes > 0
           && range.offset < range.buffer->size();
}

BufferRange clampedToBuffer(const BufferRange& range)
{
    return {range.buffer,
            range.offset,
            std::min(range.bytes, range.buffer->size() - range.offset)};
}
} // namespace

PreparedCompute::PreparedCompute(Device& deviceToUse,
                                 ComputeProgram& programToUse,
                                 int count)
    : PreparedCompute(deviceToUse, programToUse, DispatchRank::OneD, {count})
{
}

PreparedCompute::PreparedCompute(Device& deviceToUse,
                                 ComputeProgram& programToUse,
                                 int width,
                                 int height)
    : PreparedCompute(deviceToUse, programToUse, DispatchRank::TwoD, {width, height})
{
}

PreparedCompute::PreparedCompute(Device& deviceToUse,
                                 ComputeProgram& programToUse,
                                 int width,
                                 int height,
                                 int depth)
    : PreparedCompute(
          deviceToUse, programToUse, DispatchRank::ThreeD, {width, height, depth})
{
}

PreparedCompute::PreparedCompute(Device& deviceToUse,
                                 ComputeProgram& programToUse,
                                 DispatchRank rankToUse,
                                 Extents extentsToUse)
    : device(&deviceToUse)
    , program(&programToUse)
    , rank(rankToUse)
    , extents(extentsToUse)
    , impl(makeEmptyNative())
{
    device->assertOwningThread();

    auto captured = Capture {};

    if (const auto* refusal = capture(captured))
    {
        LOG("eacp: a PreparedCompute was refused: ", refusal);
        return;
    }

    impl = makeNative(*device, captured);
    valid = true;

    // Grows the program's uniform storage to the size every submit() reuses.
    packUniforms();
}

PreparedCompute::~PreparedCompute()
{
    waitNative();
}

const char* PreparedCompute::capture(Capture& captured)
{
    if (!isSupported(*device))
        return "this device's backend does not support it";

    if (!program->isValid())
        return "the program is not prepared, or its pipeline is invalid";

    if (program->dispatchRank() != rank)
        return "the kernel is written for another number of dimensions";

    if (extents.width <= 0 || extents.height <= 0 || extents.depth <= 0)
        return "the dispatch size is empty";

    if (!bindsOnlyBuffersAndUniforms(program->reflection()))
        return "the kernel binds something other than buffers and uniforms";

    captured.pipeline = &program->pipeline();
    captured.groups = dispatchGroupsCovering(
        threadGroupShapeFor(rank, captured.pipeline->threadGroupShape()),
        extents.width,
        extents.height,
        extents.depth);

    return captureBuffers(captured);
}

const char* PreparedCompute::captureBuffers(Capture& captured)
{
    auto collector = BufferCollector {};
    program->visitMembers(collector);

    const auto slotCount = std::min(maxBuffers, device->maxComputeBufferSlots());
    const auto alignment = device->storageBufferOffsetAlignment();

    for (const auto& [member, slot, access]: collector.bindings)
    {
        if (slot < 0 || slot >= slotCount)
            return "the kernel binds more buffers than the device has slots";

        if (!coversBytes(*member))
            return "a buffer member has no buffer, or an empty range of one";

        if (member->offset % alignment != 0)
            return "a buffer range is off Device::storageBufferOffsetAlignment()";

        captured.buffers[slot] = clampedToBuffer(*member);
        members[slot] = {member, access};
    }

    return nullptr;
}

const void* PreparedCompute::packUniforms()
{
    switch (rank)
    {
        case DispatchRank::OneD:
            return program->packedUniforms(extents.width);
        case DispatchRank::TwoD:
            return program->packedUniforms(extents.width, extents.height);
        case DispatchRank::ThreeD:
            return program->packedUniforms(
                extents.width, extents.height, extents.depth);
    }

    return nullptr;
}

bool PreparedCompute::isValid() const
{
    return valid;
}

bool PreparedCompute::submit()
{
    device->assertOwningThread();

    if (!valid || !isComplete())
        return false;

    const auto* uniforms = packUniforms();
    return submitNative(uniforms, program->uniformByteSize());
}

void PreparedCompute::wait()
{
    device->assertOwningThread();
    waitNative();
}

Span<std::uint8_t> PreparedCompute::bytesOfInput(const BufferRange& member) const
{
    const auto slot = capturedSlotOf(member);

    if (slot < 0 || members[slot].access != BufferAccess::Read)
        return {};

    return nativeBytes(slot);
}

Span<const std::uint8_t>
    PreparedCompute::bytesOfOutput(const BufferRange& member) const
{
    const auto slot = capturedSlotOf(member);

    if (slot < 0 || members[slot].access == BufferAccess::Read)
        return {};

    return nativeBytes(slot);
}

int PreparedCompute::capturedSlotOf(const BufferRange& member) const
{
    if (!valid)
        return -1;

    for (auto slot = 0; slot < maxBuffers; ++slot)
        if (members[slot].member == &member)
            return slot;

    return -1;
}
} // namespace eacp::GPU
