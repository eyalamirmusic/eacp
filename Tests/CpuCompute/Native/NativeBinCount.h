#pragma once

#include <eacp/GPU/CpuCompute/NativeKernel.h>

namespace CpuComputeTests
{
// GPUWidgets::BinKernel, for dispatches whose mode is countMode only. Slots are
// segments, records, pathStarts, cells, tileCounts, tileOffsets and
// tileSegments; uniforms are mode, entryCapacity and pathCount.
void nativeBinCount(const eacp::GPU::CpuCompute::NativeDispatch& dispatch,
                    eacp::GPU::CpuCompute::NativeGroupRange groups);
} // namespace CpuComputeTests
