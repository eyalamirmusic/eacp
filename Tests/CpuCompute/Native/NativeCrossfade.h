#pragma once

#include <eacp/GPU/CpuCompute/NativeKernel.h>

namespace CpuComputeTests
{
// mix(toneA, toneB, blend), shaped by x / (abs(x) + 1), times gain. Slots are
// toneA, toneB and output; uniforms are blend and gain.
void nativeCrossfade(const eacp::GPU::CpuCompute::NativeDispatch& dispatch,
                     eacp::GPU::CpuCompute::NativeGroupRange groups);
} // namespace CpuComputeTests
