#pragma once

#include <eacp/GPU/CpuCompute/Executor.h>
#include <eacp/GPU/CpuCompute/NativeKernelEmitter.h>
#include <eacp/GPU/CpuCompute/NativeKernelRegistry.h>

namespace CpuComputeTests
{
inline eacp::GPU::CpuCompute::NativeKernelTiers
    findTiers(const eacp::GPU::ComputeKernel& kernel)
{
    using namespace eacp::GPU::CpuCompute;

    auto identity = identifyNativeKernel(kernel.graph(), Plan {kernel.graph()});
    return identity ? findRegisteredNativeKernel(*identity) : NativeKernelTiers {};
}

// Runs a generated kernel's baseline compile even where the CPU runs a wider one.
struct BaselineExecutor final : eacp::GPU::CpuCompute::Executor
{
    explicit BaselineExecutor(eacp::GPU::ComputeKernel& kernel)
        : Executor(kernel)
    {
        setNativeKernel(findTiers(kernel).baseline);
    }
};
} // namespace CpuComputeTests
