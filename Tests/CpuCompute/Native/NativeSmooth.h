#pragma once

#include <eacp/GPU/CpuCompute/NativeKernel.h>

namespace CpuComputeTests
{
// The mean of each element and its neighbours, the indices wrapping modulo
// length. Slots are input and output; the uniform is length.
void nativeSmooth(const eacp::GPU::CpuCompute::NativeDispatch& dispatch,
                  eacp::GPU::CpuCompute::NativeGroupRange groups);
} // namespace CpuComputeTests
