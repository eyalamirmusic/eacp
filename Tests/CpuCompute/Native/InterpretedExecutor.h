#pragma once

#include <eacp/GPU/CpuCompute/Executor.h>

namespace CpuComputeTests
{
// Interprets even a kernel with a registered native one.
struct InterpretedExecutor final : eacp::GPU::CpuCompute::Executor
{
    explicit InterpretedExecutor(eacp::GPU::ComputeKernel& kernel,
                                 eacp::GPU::CpuCompute::PlanOptions options = {})
        : Executor(kernel, options)
    {
        setNativeKernel(nullptr);
    }
};
} // namespace CpuComputeTests
