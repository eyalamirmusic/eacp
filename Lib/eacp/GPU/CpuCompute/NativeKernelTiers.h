#pragma once

#include "NativeKernelRegistry.h"

#include <ESIMD/KernelTiers.h>

// For generated kernels, whose target links ESIMD itself.
// eacp_add_tiered_kernel_sources defines EACP_TIERED_KERNEL_SET, a name of the
// target's own, where it compiles each file for AVX2 too. Without it a file has
// only the compile it is given.

#if defined(EACP_TIERED_KERNEL_SET)
namespace eacp::GPU::CpuCompute::TieredKernels::EACP_TIERED_KERNEL_SET
{
template <std::uint64_t identity>
struct TieredKernel
{
    NativeKernel function = nullptr;
};
} // namespace eacp::GPU::CpuCompute::TieredKernels::EACP_TIERED_KERNEL_SET
#endif

#if defined(EACP_TIERED_KERNEL_SET) && defined(ESIMD_COMPILING_AVX2_TIER)

// Registers nothing itself: static initialisers run on every CPU.
#define EACP_REGISTER_NATIVE_KERNEL(kernelIdentity, kernelFunction)                 \
    namespace esimd                                                                 \
    {                                                                               \
    eacp::GPU::CpuCompute::TieredKernels::EACP_TIERED_KERNEL_SET::TieredKernel<     \
        kernelIdentity>                                                             \
        exportKernel(                                                               \
            KernelFor<eacp::GPU::CpuCompute::TieredKernels::                        \
                          EACP_TIERED_KERNEL_SET::TieredKernel<kernelIdentity>,     \
                      Avx2Tier>) noexcept                                           \
    {                                                                               \
        return {&eacp::GPU::CpuCompute::Generated::kernelFunction};                 \
    }                                                                               \
    }

#else

namespace eacp::GPU::CpuCompute::Generated
{
namespace
{
// Not esimd::widestKernel, whose stored result the images of one process can
// share, and so outlive the plugin it points into.
template <std::uint64_t identity>
NativeKernelTiers getTiers(NativeKernel baseline)
{
    auto tiers = NativeKernelTiers {baseline, baseline};

#if defined(EACP_TIERED_KERNEL_SET)
    using Kernel = TieredKernels::EACP_TIERED_KERNEL_SET::TieredKernel<identity>;

    if (esimd::cpu::hasAvx2Fma())
        tiers.widest =
            exportKernel(esimd::KernelFor<Kernel, esimd::Avx2Tier> {}).function;
#endif

    return tiers;
}
} // namespace
} // namespace eacp::GPU::CpuCompute::Generated

#define EACP_REGISTER_NATIVE_KERNEL(kernelIdentity, kernelFunction)                 \
    namespace eacp::GPU::CpuCompute::Generated                                      \
    {                                                                               \
    namespace                                                                       \
    {                                                                               \
    const auto kernelFunction##Registration = NativeKernelRegistration {            \
        kernelIdentity, getTiers<kernelIdentity>(&kernelFunction)};                 \
    }                                                                               \
    }

#endif
