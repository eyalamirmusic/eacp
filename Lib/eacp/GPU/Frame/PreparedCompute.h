#pragma once

#include "../Codegen/ComputeProgram.h"

#include <concepts>

namespace eacp::GPU
{
class Device;

template <typename Member>
concept BufferMember = requires(const Member& member) {
    { member.value } -> std::same_as<const BufferRange&>;
};

// One dispatch of a prepared kernel, submitted again and again without eacp
// allocating, locking or logging per submission. Everything belongs to the
// Device's thread.
class PreparedCompute
{
public:
    // Captures the pipeline, the buffer bindings and the size in threads. The
    // device and program must outlive this; the kernel's buffers need not. A
    // refusal logs its reason and leaves this invalid.
    PreparedCompute(Device& device, ComputeProgram& program, int count);
    PreparedCompute(Device& device, ComputeProgram& program, int width, int height);
    PreparedCompute(
        Device& device, ComputeProgram& program, int width, int height, int depth);

    // Waits for a submission in flight.
    ~PreparedCompute();

    PreparedCompute(const PreparedCompute&) = delete;
    PreparedCompute& operator=(const PreparedCompute&) = delete;

    // True on Metal only.
    static bool isSupported(const Device& device);

    // False for a program that is not prepared, binds anything but buffers and
    // uniforms, or has a buffer member with nothing assigned.
    bool isValid() const;

    // Reads the program's uniforms. False, and nothing done, while invalid or
    // the previous submission is in flight.
    bool submit();

    // True when nothing is in flight. Never blocks.
    bool isComplete() const;

    // Whether the last submission ended in a GPU error; false while in flight.
    bool failed() const;

    // Sleeps until nothing is in flight, so not for an audio callback.
    void wait();

    // The bytes the captured binding covers, valid as long as this is. Touch
    // them only while isComplete(). Empty for a member that was not captured or
    // that the kernel writes.
    template <typename Member>
        requires BufferMember<Uniform<Member>>
    Span<std::uint8_t> inputBytes(const Uniform<Member>& member) const
    {
        return bytesOfInput(member.value);
    }

    // As inputBytes, for a member the kernel writes, atomics included.
    template <typename Member>
        requires BufferMember<Uniform<Member>>
    Span<const std::uint8_t> outputBytes(const Uniform<Member>& member) const
    {
        return bytesOfOutput(member.value);
    }

    static constexpr int maxBuffers = ComputePass::maxBufferSlots;

private:
    friend class RealtimeComputeDispatch;

    struct Extents
    {
        int width = 1;
        int height = 1;
        int depth = 1;
    };

    struct CapturedMember
    {
        const BufferRange* member = nullptr;
        BufferAccess access = BufferAccess::Read;
    };

    struct Capture;
    struct Native;

    PreparedCompute(Device& deviceToUse,
                    ComputeProgram& programToUse,
                    DispatchRank rankToUse,
                    Extents extentsToUse);

    const char* capture(Capture& captured);
    const char* captureBuffers(Capture& captured);
    const void* packUniforms();

    Span<std::uint8_t> bytesOfInput(const BufferRange& member) const;
    Span<const std::uint8_t> bytesOfOutput(const BufferRange& member) const;
    int capturedSlotOf(const BufferRange& member) const;

    static Pimpl<Native> makeEmptyNative();
    static Pimpl<Native> makeNative(Device& device, const Capture& captured);
    bool submitNative(const void* uniforms, int uniformByteSize);
    void waitNative();
    Span<std::uint8_t> nativeBytes(int slot) const;

    Device* device = nullptr;
    ComputeProgram* program = nullptr;
    DispatchRank rank = DispatchRank::OneD;
    Extents extents;
    Array<CapturedMember, maxBuffers> members {};
    bool valid = false;

    Pimpl<Native> impl;
};
} // namespace eacp::GPU
