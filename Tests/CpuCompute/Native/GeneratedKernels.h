#pragma once

#include "BlockKernels.h"
#include "ComponentwiseKernels.h"
#include "ControlFlowKernels.h"
#include "DivisionKernels.h"
#include "GeometricKernels.h"
#include "IntegerVectorKernels.h"
#include "LaneHelperKernels.h"
#include "MatrixKernels.h"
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
    visit(OscillatorKernel {}, "Oscillator");
    visit(SaturatorKernel {}, "Saturator");
    visit(InPlaceSaturatorKernel {}, "InPlaceSaturator");
    visit(SubharmonicsKernel {}, "Subharmonics");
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
    visit(ComponentwiseArithmeticKernel<2> {}, "Float2Arithmetic");
    visit(ComponentwiseArithmeticKernel<3> {}, "Float3Arithmetic");
    visit(ComponentwiseArithmeticKernel<4> {}, "Float4Arithmetic");
    visit(ComponentwiseMathKernel<2> {}, "Float2Math");
    visit(ComponentwiseMathKernel<3> {}, "Float3Math");
    visit(ComponentwiseMathKernel<4> {}, "Float4Math");
    visit(ComponentwiseUnaryKernel<1> {}, "FloatUnary");
    visit(ComponentwiseUnaryKernel<2> {}, "Float2Unary");
    visit(ComponentwiseUnaryKernel<3> {}, "Float3Unary");
    visit(ComponentwiseUnaryKernel<4> {}, "Float4Unary");
    visit(ComponentwiseBoundsKernel<1> {}, "FloatBounds");
    visit(ComponentwiseBoundsKernel<2> {}, "Float2Bounds");
    visit(ComponentwiseBoundsKernel<3> {}, "Float3Bounds");
    visit(ComponentwiseBoundsKernel<4> {}, "Float4Bounds");
    visit(ComponentwiseBlendKernel<1> {}, "FloatBlend");
    visit(ComponentwiseBlendKernel<2> {}, "Float2Blend");
    visit(ComponentwiseBlendKernel<3> {}, "Float3Blend");
    visit(ComponentwiseBlendKernel<4> {}, "Float4Blend");
    visit(ComponentwiseCircularKernel<1> {}, "FloatCircular");
    visit(ComponentwiseCircularKernel<2> {}, "Float2Circular");
    visit(ComponentwiseCircularKernel<3> {}, "Float3Circular");
    visit(ComponentwiseCircularKernel<4> {}, "Float4Circular");
    visit(ComponentwiseHyperbolicKernel<1> {}, "FloatHyperbolic");
    visit(ComponentwiseHyperbolicKernel<2> {}, "Float2Hyperbolic");
    visit(ComponentwiseHyperbolicKernel<3> {}, "Float3Hyperbolic");
    visit(ComponentwiseHyperbolicKernel<4> {}, "Float4Hyperbolic");
    visit(ComponentwiseExponentialKernel<1> {}, "FloatExponential");
    visit(ComponentwiseExponentialKernel<2> {}, "Float2Exponential");
    visit(ComponentwiseExponentialKernel<3> {}, "Float3Exponential");
    visit(ComponentwiseExponentialKernel<4> {}, "Float4Exponential");
    visit(ComponentwisePowerKernel<1> {}, "FloatPower");
    visit(ComponentwisePowerKernel<2> {}, "Float2Power");
    visit(ComponentwisePowerKernel<3> {}, "Float3Power");
    visit(ComponentwisePowerKernel<4> {}, "Float4Power");
    visit(GeometricMeasureKernel<2> {}, "Float2Measure");
    visit(GeometricMeasureKernel<3> {}, "Float3Measure");
    visit(GeometricMeasureKernel<4> {}, "Float4Measure");
    visit(GeometricTurnKernel<2> {}, "Float2Turn");
    visit(GeometricTurnKernel<3> {}, "Float3Turn");
    visit(GeometricTurnKernel<4> {}, "Float4Turn");
    visit(GeometricCrossKernel {}, "Cross");
    visit(ComponentwiseHelperKernel<1> {}, "FloatHelper");
    visit(ComponentwiseHelperKernel<2> {}, "Float2Helper");
    visit(ComponentwiseHelperKernel<3> {}, "Float3Helper");
    visit(ComponentwiseHelperKernel<4> {}, "Float4Helper");
    visit(BitCountKernel<UInt> {}, "UnsignedBitCount");
    visit(BitCountKernel<Int> {}, "SignedBitCount");
    visit(BitFieldKernel<UInt> {}, "UnsignedBitField");
    visit(BitFieldKernel<Int> {}, "SignedBitField");
    visit(PackedValueKernel {}, "PackedValue");
    visit(UnpackPairsKernel {}, "UnpackPairs");
    visit(UnpackQuadsKernel {}, "UnpackQuads");
    visit(NarrowReadKernel {}, "NarrowRead");
    visit(IntegerVectorArithmeticKernel<Int, 2> {}, "Int2Arithmetic");
    visit(IntegerVectorArithmeticKernel<Int, 3> {}, "Int3Arithmetic");
    visit(IntegerVectorArithmeticKernel<Int, 4> {}, "Int4Arithmetic");
    visit(IntegerVectorArithmeticKernel<UInt, 2> {}, "UInt2Arithmetic");
    visit(IntegerVectorArithmeticKernel<UInt, 3> {}, "UInt3Arithmetic");
    visit(IntegerVectorArithmeticKernel<UInt, 4> {}, "UInt4Arithmetic");
    visit(VectorComparisonKernel<Float, 2> {}, "Float2Comparison");
    visit(VectorComparisonKernel<Float, 3> {}, "Float3Comparison");
    visit(VectorComparisonKernel<Float, 4> {}, "Float4Comparison");
    visit(VectorComparisonKernel<Int, 2> {}, "Int2Comparison");
    visit(VectorComparisonKernel<Int, 3> {}, "Int3Comparison");
    visit(VectorComparisonKernel<Int, 4> {}, "Int4Comparison");
    visit(VectorComparisonKernel<UInt, 2> {}, "UInt2Comparison");
    visit(VectorComparisonKernel<UInt, 3> {}, "UInt3Comparison");
    visit(VectorComparisonKernel<UInt, 4> {}, "UInt4Comparison");
    visit(VectorConversionKernel<2> {}, "PairConversion");
    visit(VectorConversionKernel<3> {}, "TripleConversion");
    visit(VectorConversionKernel<4> {}, "QuadConversion");
    visit(VectorBitsKernel<Int, 2> {}, "Int2Bits");
    visit(VectorBitsKernel<Int, 3> {}, "Int3Bits");
    visit(VectorBitsKernel<Int, 4> {}, "Int4Bits");
    visit(VectorBitsKernel<UInt, 2> {}, "UInt2Bits");
    visit(VectorBitsKernel<UInt, 3> {}, "UInt3Bits");
    visit(VectorBitsKernel<UInt, 4> {}, "UInt4Bits");
    visit(IntegerVectorMemoryKernel<Int, 2> {}, "Int2Memory");
    visit(IntegerVectorMemoryKernel<Int, 3> {}, "Int3Memory");
    visit(IntegerVectorMemoryKernel<Int, 4> {}, "Int4Memory");
    visit(IntegerVectorMemoryKernel<UInt, 2> {}, "UInt2Memory");
    visit(IntegerVectorMemoryKernel<UInt, 3> {}, "UInt3Memory");
    visit(IntegerVectorMemoryKernel<UInt, 4> {}, "UInt4Memory");
    visit(PackedBytesKernel {}, "PackedBytes");
    visit(IntegerDivisionKernel<Int, 1> {}, "IntDivision");
    visit(IntegerDivisionKernel<Int, 2> {}, "Int2Division");
    visit(IntegerDivisionKernel<Int, 3> {}, "Int3Division");
    visit(IntegerDivisionKernel<Int, 4> {}, "Int4Division");
    visit(IntegerDivisionKernel<UInt, 1> {}, "UIntDivision");
    visit(IntegerDivisionKernel<UInt, 2> {}, "UInt2Division");
    visit(IntegerDivisionKernel<UInt, 3> {}, "UInt3Division");
    visit(IntegerDivisionKernel<UInt, 4> {}, "UInt4Division");
    visit(MixedSignDivisionKernel {}, "MixedSignDivision");
    visit(BoolEqualityKernel {}, "BoolEquality");
    visit(UniformLayoutKernel {}, "UniformLayout");
    visit(MatrixProductKernel<2, 2> {}, "Float2x2Product");
    visit(MatrixProductKernel<2, 3> {}, "Float2x3Product");
    visit(MatrixProductKernel<2, 4> {}, "Float2x4Product");
    visit(MatrixProductKernel<3, 2> {}, "Float3x2Product");
    visit(MatrixProductKernel<3, 3> {}, "Float3x3Product");
    visit(MatrixProductKernel<3, 4> {}, "Float3x4Product");
    visit(MatrixProductKernel<4, 2> {}, "Float4x2Product");
    visit(MatrixProductKernel<4, 3> {}, "Float4x3Product");
    visit(MatrixProductKernel<4, 4> {}, "Float4x4Product");
    visit(MatrixValueKernel<2, 2> {}, "Float2x2Value");
    visit(MatrixValueKernel<2, 3> {}, "Float2x3Value");
    visit(MatrixValueKernel<2, 4> {}, "Float2x4Value");
    visit(MatrixValueKernel<3, 2> {}, "Float3x2Value");
    visit(MatrixValueKernel<3, 3> {}, "Float3x3Value");
    visit(MatrixValueKernel<3, 4> {}, "Float3x4Value");
    visit(MatrixValueKernel<4, 2> {}, "Float4x2Value");
    visit(MatrixValueKernel<4, 3> {}, "Float4x3Value");
    visit(MatrixValueKernel<4, 4> {}, "Float4x4Value");
    visit(DeterminantKernel<2> {}, "PairDeterminant");
    visit(DeterminantKernel<3> {}, "TripleDeterminant");
    visit(DeterminantKernel<4> {}, "QuadDeterminant");
    visit(ChainedCallsKernel<1> {}, "FloatChained");
    visit(ChainedCallsKernel<2> {}, "Float2Chained");
    visit(ChainedCallsKernel<3> {}, "Float3Chained");
    visit(ChainedCallsKernel<4> {}, "Float4Chained");
    visit(ReassignedCallsKernel {}, "ReassignedCalls");
    visit(NestedCallsKernel {}, "NestedCalls");
    visit(InPlaceCallsKernel {}, "InPlaceCalls");
    visit(OwnElementCallsKernel {}, "OwnElementCalls");
    visit(NeighbourCallsKernel {}, "NeighbourCalls");
    visit(UniformLoopCallsKernel<1> {}, "FloatUniformLoopCalls");
    visit(UniformLoopCallsKernel<3> {}, "Float3UniformLoopCalls");
    visit(NestedLoopCallsKernel {}, "NestedLoopCalls");
    visit(ContinuingLoopCallsKernel {}, "ContinuingLoopCalls");
    visit(StagedSaturatorKernel {}, "StagedSaturator");
    visit(ComponentwiseCircularKernel<1, true> {}, "FloatNestedCircular");
    visit(ComponentwiseCircularKernel<3, true> {}, "Float3NestedCircular");
    visit(ComponentwiseHyperbolicKernel<1, true> {}, "FloatNestedHyperbolic");
    visit(ComponentwiseHyperbolicKernel<3, true> {}, "Float3NestedHyperbolic");
    visit(ComponentwiseExponentialKernel<1, true> {}, "FloatNestedExponential");
    visit(ComponentwiseExponentialKernel<3, true> {}, "Float3NestedExponential");
    visit(ComponentwisePowerKernel<1, true> {}, "FloatNestedPower");
    visit(ComponentwisePowerKernel<3, true> {}, "Float3NestedPower");
}
} // namespace CpuComputeTests
