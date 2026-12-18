#pragma once

#include <eacp/GPU/GPU.h>

#include <cstdint>

namespace eacp::Testing
{
template <typename T>
GPU::Buffer storageBufferOf(const Vector<T>& values)
{
    return GPU::Device::shared().makeBuffer(values, GPU::BufferUsage::Storage);
}

// Uninitialised.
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

// The kernel's writes can be read back on return.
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
