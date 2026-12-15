#pragma once

#include <eacp/GPU/GPU.h>

#include <cstdint>

// Typed host <-> storage-buffer copies and the one-shot GPU dispatch: what a
// device case writes around its kernel, so the case reads as the kernel.

namespace eacp::Testing
{
template <typename T>
GPU::Buffer storageBufferOf(const Vector<T>& values)
{
    return GPU::Device::shared().makeBuffer(values, GPU::BufferUsage::Storage);
}

// Room for count Ts, uninitialised: a kernel's output.
template <typename T>
GPU::Buffer outputBuffer(int count)
{
    return GPU::Device::shared().makeBuffer((std::int64_t) sizeof(T) * count,
                                            GPU::BufferUsage::Storage);
}

template <typename T>
Vector<T> readBack(const GPU::Buffer& buffer, int count)
{
    auto values = Vector<T>(count);
    buffer.read(values.data(), (std::int64_t) sizeof(T) * count);
    return values;
}

// One compute pass on a command buffer of its own, committed, so its writes
// can be read back on return.
template <typename Program, typename... Extents>
void dispatchAndWait(Program& kernel, Extents... extents)
{
    auto commands = GPU::Device::shared().makeCommandBuffer();

    {
        auto pass = commands.beginCompute();
        pass.dispatch(kernel, extents...);
    }

    commands.commit();
}
} // namespace eacp::Testing
