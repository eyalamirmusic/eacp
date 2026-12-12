#pragma once

#include "CodegenCommon.h"

#include <eacp/GPU/GPU.h>

#include <cstdint>

// Typed host <-> storage-buffer copies and the one-shot GPU dispatch: what a
// device case writes around its kernel, so the case reads as the kernel.

template <typename T>
eacp::GPU::Buffer storageBufferOf(const eacp::Vector<T>& values)
{
    return eacp::GPU::Device::shared().makeBuffer(values,
                                                  eacp::GPU::BufferUsage::Storage);
}

// Room for count Ts, uninitialised: a kernel's output.
template <typename T>
eacp::GPU::Buffer outputBuffer(int count)
{
    return eacp::GPU::Device::shared().makeBuffer((std::int64_t) sizeof(T) * count,
                                                  eacp::GPU::BufferUsage::Storage);
}

template <typename T>
eacp::Vector<T> readBack(const eacp::GPU::Buffer& buffer, int count)
{
    auto values = eacp::Vector<T>(count);
    buffer.read(values.data(), (std::int64_t) sizeof(T) * count);
    return values;
}

// The twin of CrossChecks::dispatchOnCpu: one compute pass on a command
// buffer of its own, committed, so its writes can be read back on return.
template <typename Program, typename... Extents>
void dispatchAndWait(Program& kernel, Extents... extents)
{
    auto commands = eacp::GPU::Device::shared().makeCommandBuffer();

    {
        auto pass = commands.beginCompute();
        pass.dispatch(kernel, extents...);
    }

    commands.commit();
}
