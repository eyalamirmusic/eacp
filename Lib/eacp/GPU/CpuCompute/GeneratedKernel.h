#pragma once

#include "NativeKernel.h"

#include <cstdint>

namespace eacp::GPU::CpuCompute
{
// What a generated kernel's file exports to its target's registration file. `Set`
// is an incomplete type naming the target, so that two targets linked together
// can each hold a kernel of the same identity.
template <typename Set, std::uint64_t identity>
struct GeneratedKernel
{
    NativeKernel function = nullptr;
};
} // namespace eacp::GPU::CpuCompute
