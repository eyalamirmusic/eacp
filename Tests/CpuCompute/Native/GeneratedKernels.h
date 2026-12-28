#pragma once

#include "BenchKernels.h"
#include "BlockKernels.h"
#include "ControlFlowKernels.h"
#include "MemoryKernels.h"
#include "OperationKernels.h"
#include "StreamKernels.h"
#include "VectorKernels.h"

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
    visit(TrigonometryKernel {}, "Trigonometry");
    visit(ExponentialKernel {}, "Exponential");
    visit(ShapingKernel {}, "Shaping");
    visit(CompositeKernel {}, "Composite");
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
    visit(VectorArithmeticKernel<2> {}, "VectorArithmetic2");
    visit(VectorArithmeticKernel<3> {}, "VectorArithmetic3");
    visit(VectorArithmeticKernel<4> {}, "VectorArithmetic4");
    visit(VectorMathKernel<2> {}, "VectorMath2");
    visit(VectorMathKernel<3> {}, "VectorMath3");
    visit(VectorMathKernel<4> {}, "VectorMath4");
    visit(VectorIntegerKernel<2> {}, "VectorInteger2");
    visit(VectorIntegerKernel<3> {}, "VectorInteger3");
    visit(VectorIntegerKernel<4> {}, "VectorInteger4");
    visit(VectorLocalsKernel {}, "VectorLocals");
    visit(VectorGeometryKernel<2> {}, "VectorGeometry2");
    visit(VectorGeometryKernel<3> {}, "VectorGeometry3");
    visit(VectorGeometryKernel<4> {}, "VectorGeometry4");
    visit(UniformGeometryKernel {}, "UniformGeometry");
    visit(DotNormalizeKernel {}, "DotNormalize");
    visit(PowKernel {}, "Pow");
    visit(SineExpKernel {}, "SineExp");
    visit(DampedSineKernel {}, "DampedSine");
    visit(StagedKernel {}, "Staged");
    visit(TwoArgumentKernel {}, "TwoArgument");
    visit(VectorStagesKernel {}, "VectorStages");
    visit(InPlaceKernel {}, "InPlace");
    visit(ReadBackKernel {}, "ReadBack");
    visit(SharedOutputKernel {}, "SharedOutput");
}
} // namespace CpuComputeTests
