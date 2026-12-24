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
constexpr std::int64_t pairRejectStep = 2;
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

// The phase a row stops in when it finds more crossings than its scratch holds.
constexpr int coverageOverflow = 15;

// Per row slot, words of the rows buffer: the first piece, the piece count, the
// scratch offset, the pixel row from the bottom, the crossing capacity, where in
// `pieces` the row's piece indices sorted by their lower end start, the first
// column of the row's window and its column count, where in `coverage` the
// row's window starts, whether the fill is even-odd, two unused.
constexpr int coverageRowWords = 12;

// The state word where a dispatch leaves the fuel the row spent in it.
constexpr int coverageUsedWord = 30;

// The pairs of a row's pieces whose x extents meet and whose y extents overlap:
// only they can cross, so this bounds the crossings the kernel stores.
std::int64_t coverageCrossingBound(const Vector<Canvas::EdgePiece>& rowPieces);

// Per pixel row, the scratch words of a row of `pieces` edge pieces with at most
// `crossings` crossings and a window `columns` wide.
std::int64_t coverageScratchWords(int pieces, std::int64_t crossings, int columns);

// An upper bound on the fuel the kernel spends on one row, from the bounds of
// its loops: its phases, every pair test, every slab boundary a crossing can
// add, every piece in every slab, every column a run can cross and every
// column of the window.
double coverageWorkBound(const Vector<Canvas::EdgePiece>& rowPieces,
                         std::int64_t crossings,
                         int columns);

// accumulateCoverage of eacp-canvas for one fill, in 32-bit integers only, as a
// resumable program: a thread takes one row and works until its fuel is spent,
// leaving its state for the next dispatch, then writes the row's coverage over
// the row's window, the columns between the fill's leftmost and rightmost piece
// (outside it the coverage is zero, as every row's boundaries cancel).
//
// items: (row slot, fuel) per thread. rows: coverageRowWords per slot. pieces:
// (x0, y0, x1, y1) in 1/4096 pixel, as EdgePiece holds them. state:
// coverageStateWords per slot, zero before the first dispatch. Rows of several
// fills may share a dispatch, each writing its own window of `coverage`.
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

    EACP_SHADER(pieces, rows, items, state, scratch, coverage)
};

// One thread per pixel of a rectangle of the canvas (rows from the top).
// Within the window, the coverage is `coverage` from `coverageBase` on, a row of
// windowWidth words after another; outside it the coverage is zero.
// The clip buffer holds clip slots of one word per pixel; a clip writes the
// slot at `clipBase`, and a fill reads it there. clipMode: the slot becomes
// the slot at `sourceClipBase` (which may be itself) multiplied by the
// coverage, to nearest. setClipMode: the slot becomes the coverage. paintMode
// and colorMode first multiply the coverage by the clip by `clipRule`; then
// paintMode lands it source-over on
// an alpha target, and colorMode blends `color` (premultiplied RGBA, red in
// the low byte) by `blend` into an RGBA target where the coverage is not zero.
struct PaintKernel final : GPU::ComputeProgram
{
    static constexpr unsigned paintMode = 0;
    static constexpr unsigned clipMode = 1;
    static constexpr unsigned setClipMode = 2;
    static constexpr unsigned colorMode = 3;

    static constexpr unsigned noClip = 0;
    static constexpr unsigned clipToNearest = 1;
    static constexpr unsigned clipRoundingDown = 2;

    // Canvas::BlendMode's normal, copy and clear.
    static constexpr unsigned normalBlend = 0;
    static constexpr unsigned copyBlend = 1;
    static constexpr unsigned clearBlend = 2;

    PaintKernel();

    void define() override;

    GPU::Uniform<GPU::UIntInputBuffer> coverage;
    GPU::Uniform<GPU::UIntOutputBuffer> clip;
    GPU::Uniform<GPU::UIntOutputBuffer> target;

    // One dispatch paints the rectangle's pixels from `firstPixel` on, at most
    // `paintPixels`.
    static constexpr int paintPixels = 1 << 21;

    GPU::Uniform<GPU::UInt> firstPixel;
    GPU::Uniform<GPU::UInt> pixelCount;
    GPU::Uniform<GPU::UInt> canvasWidth;
    GPU::Uniform<GPU::UInt> rectLeft;
    GPU::Uniform<GPU::UInt> rectTop;
    GPU::Uniform<GPU::UInt> rectWidth;
    GPU::Uniform<GPU::UInt> windowLeft;
    GPU::Uniform<GPU::UInt> windowTop;
    GPU::Uniform<GPU::UInt> windowWidth;
    GPU::Uniform<GPU::UInt> windowRows;
    GPU::Uniform<GPU::UInt> coverageBase;
    GPU::Uniform<GPU::UInt> mode;
    GPU::Uniform<GPU::UInt> clipRule;
    GPU::Uniform<GPU::UInt> color;
    GPU::Uniform<GPU::UInt> blend;
    GPU::Uniform<GPU::UInt> clipBase;
    GPU::Uniform<GPU::UInt> sourceClipBase;

    EACP_SHADER(coverage,
                clip,
                target,
                firstPixel,
                pixelCount,
                canvasWidth,
                rectLeft,
                rectTop,
                rectWidth,
                windowLeft,
                windowTop,
                windowWidth,
                windowRows,
                coverageBase,
                mode,
                clipRule,
                color,
                blend,
                clipBase,
                sourceClipBase)
};
} // namespace eacp::CanvasGPU
