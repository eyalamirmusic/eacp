#pragma once

#include <eacp/Canvas/Edges.h>
#include <eacp/GPU/GPU.h>

namespace eacp::CanvasGPU
{
// The coverage kernel's fuel: every iteration of its loop costs one, and a step
// that divides costs `division` more per 64-bit division, a 32-step loop.
namespace CoverageCost
{
constexpr std::int64_t division = 40;
constexpr std::int64_t pairStep = 1 + 5 * division;
constexpr std::int64_t keepStep = 1 + division;
constexpr std::int64_t addStep = 1 + 2 * division;
constexpr std::int64_t flushStep = 1 + 2 * division;
constexpr std::int64_t columnStep = 1 + division;

// A thread stops once its fuel is spent, so it may overrun by one step.
constexpr std::int64_t maxStep = pairStep;
} // namespace CoverageCost

// The words of one row's resumable state, kept between dispatches.
constexpr int coverageStateWords = 32;

// The state word holding a row's phase; `coverageDone` once its coverage is
// written.
constexpr int coveragePhaseWord = 0;
constexpr int coverageDone = 13;

// The state word where a dispatch leaves the fuel the row spent in it.
constexpr int coverageUsedWord = 30;

// Per pixel row, the scratch words of a row of `pieces` edge pieces on a bitmap
// `width` wide.
std::int64_t coverageScratchWords(int pieces, int width);

// An upper bound on the fuel the kernel spends on one row, from the bounds of
// its loops: its phases, every slab boundary a pair of pieces can add, every
// piece in every slab and every column a run can cross.
double coverageWorkBound(const Vector<Canvas::EdgePiece>& rowPieces, int width);

// accumulateCoverage of eacp-canvas for one fill, in 32-bit integers only, as a
// resumable program: a thread takes one row and works until its fuel is spent,
// leaving its state for the next dispatch, then writes the row's coverage.
//
// items: (row slot, fuel) per thread. rows: per slot, the first piece, the
// piece count, the scratch offset and the pixel row from the bottom. pieces:
// (x0, y0, x1, y1) in 1/4096 pixel, as EdgePiece holds them. state:
// coverageStateWords per slot, zero before the first dispatch.
struct CoverageKernel final : GPU::ComputeProgram
{
    CoverageKernel();

    void define() override;

    GPU::Uniform<GPU::IntInputBuffer> pieces;
    GPU::Uniform<GPU::UIntInputBuffer> rows;
    GPU::Uniform<GPU::UIntInputBuffer> items;
    GPU::Uniform<GPU::IntOutputBuffer> state;
    GPU::Uniform<GPU::IntOutputBuffer> scratch;
    GPU::Uniform<GPU::UIntOutputBuffer> coverage;

    GPU::Uniform<GPU::UInt> width;
    GPU::Uniform<GPU::UInt> height;
    GPU::Uniform<GPU::UInt> evenOdd;

    EACP_SHADER(
        pieces, rows, items, state, scratch, coverage, width, height, evenOdd)
};

// One thread per pixel. paintMode: the coverage, multiplied by the clip when
// hasClip, lands source-over on the target. clipMode: the clip is multiplied by
// the coverage. setClipMode: the clip becomes the coverage.
struct PaintKernel final : GPU::ComputeProgram
{
    static constexpr unsigned paintMode = 0;
    static constexpr unsigned clipMode = 1;
    static constexpr unsigned setClipMode = 2;

    PaintKernel();

    void define() override;

    GPU::Uniform<GPU::UIntInputBuffer> coverage;
    GPU::Uniform<GPU::UIntOutputBuffer> clip;
    GPU::Uniform<GPU::UIntOutputBuffer> target;

    GPU::Uniform<GPU::UInt> pixelCount;
    GPU::Uniform<GPU::UInt> mode;
    GPU::Uniform<GPU::UInt> hasClip;

    EACP_SHADER(coverage, clip, target, pixelCount, mode, hasClip)
};
} // namespace eacp::CanvasGPU
