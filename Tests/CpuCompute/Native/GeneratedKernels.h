#pragma once

#include "ControlFlowKernels.h"
#include "MemoryKernels.h"
#include "OperationKernels.h"
#include "StreamKernels.h"

namespace CpuComputeTests
{
// Calls visit(kernel, name) for each kernel CpuComputeNativeKernels registers,
// but for GPUWidgets::BinKernel, which it has where the build has
// eacp-gpuwidgets.
template <typename Visit>
void forEachGeneratedKernel(const Visit& visit)
{
    visit(CrossfadeKernel {}, "Crossfade");
    visit(SmoothKernel {}, "Smooth");
    visit(UnsignedKernel {}, "Unsigned");
    visit(SignedKernel {}, "Signed");
    visit(SelectionKernel {}, "Selection");
    visit(RoundingKernel {}, "Rounding");
    visit(ConversionKernel {}, "Conversion");
    visit(NamingKernel {}, "Naming");
    visit(BranchingKernel {}, "Branching");
    visit(LoopingKernel {}, "Looping");
    visit(JumpingKernel {}, "Jumping");
    visit(UniformJumpsKernel {}, "UniformJumps");
    visit(RememberingKernel {}, "Remembering");
    visit(RepeatingKernel {}, "Repeating");
    visit(ReadingKernel {}, "Reading");
    visit(UnevenLoopKernel {}, "UnevenLoop");
    visit(AtomicKernel {}, "Atomic");
    visit(AtomicLoadKernel {}, "AtomicLoad");
    visit(VectorKernel {}, "Vector");
    visit(ScatterKernel {}, "Scatter");
}
} // namespace CpuComputeTests
