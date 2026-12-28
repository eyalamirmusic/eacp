#pragma once

#include "NativeKernel.h"

#include <cstdint>

namespace eacp::GPU::CpuCompute
{
// One kernel compiled at the build's own instruction set and at the widest this
// CPU runs, which are the same function where there is only one compile.
struct NativeKernelTiers
{
    NativeKernel baseline = nullptr;
    NativeKernel widest = nullptr;
};

// While it lives, an Executor made for a kernel of this identity (see
// identifyNativeKernel) runs the widest tier. An executor already made keeps the
// function, whose code must outlive it. Any thread may make or destroy one,
// during static initialisation too.
class NativeKernelRegistration
{
public:
    NativeKernelRegistration(std::uint64_t identityToMatch,
                             NativeKernel functionToRun);
    NativeKernelRegistration(std::uint64_t identityToMatch,
                             NativeKernelTiers tiersToRun);
    ~NativeKernelRegistration();

    NativeKernelRegistration(const NativeKernelRegistration&) = delete;
    NativeKernelRegistration& operator=(const NativeKernelRegistration&) = delete;

    constexpr std::uint64_t identity() const { return kernelIdentity; }
    constexpr const NativeKernelTiers& tiers() const { return kernelTiers; }

private:
    std::uint64_t kernelIdentity = 0;
    NativeKernelTiers kernelTiers;
};

bool hasRegisteredNativeKernels();

// Null when none is registered; any of them when several are.
NativeKernelTiers findRegisteredNativeKernel(std::uint64_t identity);
} // namespace eacp::GPU::CpuCompute
