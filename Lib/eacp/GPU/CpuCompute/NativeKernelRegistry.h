#pragma once

#include "NativeKernel.h"

#include <cstdint>

namespace eacp::GPU::CpuCompute
{
// While it lives, an Executor made for a kernel of this identity (see
// identifyNativeKernel) runs `function`. An executor already made keeps the
// function, whose code must outlive it. Any thread may make or destroy one,
// during static initialisation too.
class NativeKernelRegistration
{
public:
    NativeKernelRegistration(std::uint64_t identityToMatch,
                             NativeKernel functionToRun);
    ~NativeKernelRegistration();

    NativeKernelRegistration(const NativeKernelRegistration&) = delete;
    NativeKernelRegistration& operator=(const NativeKernelRegistration&) = delete;

    constexpr std::uint64_t identity() const { return kernelIdentity; }
    constexpr NativeKernel function() const { return kernelFunction; }

private:
    std::uint64_t kernelIdentity = 0;
    NativeKernel kernelFunction = nullptr;
};

bool hasRegisteredNativeKernels();

// Null when none is registered; any of them when several are.
NativeKernel findRegisteredNativeKernel(std::uint64_t identity);
} // namespace eacp::GPU::CpuCompute
