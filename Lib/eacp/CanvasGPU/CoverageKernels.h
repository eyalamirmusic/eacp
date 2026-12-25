#pragma once

#include "BlendKernels.h"

#include <eacp/Canvas/Edges.h>
#include <eacp/Canvas/RectRaster.h>
#include <eacp/GPU/GPU.h>

namespace eacp::CanvasGPU
{
// The coverage kernel's fuel: every step of a phase costs one, and `division`
// more per 64-bit division, a 32-step loop. An iteration of its loop takes one
// step, or several of the phases of a slab, costing less than `maxStep` in all.
namespace CoverageCost
{
constexpr std::int64_t division = 40;
constexpr std::int64_t pairStep = 1 + 5 * division;
constexpr std::int64_t pairRejectStep = 2;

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
// `pieces` the row's piece indices sorted by their lower end start (those sorted
// by their left end follow), the first column of the row's window and its column
// count, where in `coverage` the row's window starts, whether the fill is
// even-odd, two unused.
constexpr int coverageRowWords = 12;

// The state word where a dispatch leaves the fuel the row spent in it.
constexpr int coverageUsedWord = 30;

// The pairs of a row's pieces the kernel tests, and those of them whose x and y
// extents overlap: only they can cross, so they bound the crossings it stores.
struct CoveragePairs
{
    std::int64_t tested = 0;
    std::int64_t crossings = 0;
};

// Also adds the row's piece indices to `byLeft`, sorted by their left end.
CoveragePairs coveragePairs(const Canvas::RowPieces& rowPieces,
                            Vector<std::int32_t>& byLeft);

// The slabs the piece ends alone cut a row into: their number, the most pieces
// spanning one, and over all slabs the sums of the pieces spanning each, of the
// pairs of those, and of the slab boundaries strictly inside a piece.
struct CoverageSlabs
{
    double count = 0;
    double deepest = 0;
    double spanning = 0;
    double spanningPairs = 0;
    double cuts = 0;
};

CoverageSlabs coverageSlabs(const Canvas::RowPieces& rowPieces);

// Per pixel row, the scratch words of a row of `pieces` edge pieces with at most
// `crossings` crossings and a window `columns` wide.
std::int64_t coverageScratchWords(int pieces, std::int64_t crossings, int columns);

// An upper bound on the fuel the kernel spends on one row, each crossing
// splitting a slab as deep as the deepest.
double coverageWorkBound(int pieces,
                         const CoveragePairs& pairs,
                         const CoverageSlabs& slabs,
                         int columns);

// accumulateCoverage of eacp-canvas for one fill, in 32-bit integers only, as a
// resumable program: a thread takes one row and works until its fuel is spent,
// leaving its state for the next dispatch, then writes the row's coverage over
// the row's window, the columns between the fill's leftmost and rightmost piece
// (outside it the coverage is zero, as every row's boundaries cancel).
//
// items: (row slot, fuel) per thread. rows: coverageRowWords per slot. pieces:
// (x0, y0, x1, y1) in 1/4096 pixel, as EdgePiece holds them, each within one
// pixel column. state: coverageStateWords per slot, zero before the first
// dispatch. Rows of several fills may share a dispatch, each writing its own
// window of `coverage`.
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

// A thin stroke's block in the hairline buffer: its width table (257 values,
// two to a word, the lower index in the low half), each record's first item,
// then its records of hairlineRecordWords, one per segment or rectangle.
constexpr int hairlineTableWords = 132;
constexpr int hairlineRecordWords = 24;

// The words of a record. A segment: Canvas::HairlineSegment's fields, its end
// columns' first rows and values (two to a word), and the columns
// [itemFirst, itemLast) it takes items for. A rectangle: its fields, its nine
// values (row by row, two to a word), and the rows [itemFirst, itemLast).
namespace HairlineWord
{
constexpr int kind = 0;
constexpr int yMajor = 1;
constexpr int level = 2;
constexpr int first = 3;
constexpr int last = 4;
constexpr int startColumn = 5;
constexpr int endColumn = 6;
constexpr int origin = 7;
constexpr int centre = 8;
constexpr int stepWhole = 9;
constexpr int stepFraction = 10;
constexpr int slope = 11;
constexpr int halfThickness = 12;
constexpr int startRow = 13;
constexpr int startValues = 14;
constexpr int endRow = 17;
constexpr int endValues = 18;
constexpr int itemFirst = 21;
constexpr int itemLast = 22;

constexpr int firstColumn = 3;
constexpr int lastColumn = 4;
constexpr int firstRow = 5;
constexpr int lastRow = 6;
constexpr int left = 7;
constexpr int top = 8;
constexpr int right = 9;
constexpr int bottom = 10;
constexpr int values = 11;

constexpr unsigned segmentKind = 0;
constexpr unsigned rectangleKind = 1;
} // namespace HairlineWord

// Per pixel of a thin stroke's window (rows from the top), the words its
// passes add up: the largest whole-column value, the sum of whole-column
// values, the sum of end-column values and the curve ribbons' coverage.
constexpr int hairlineSumWords = 4;

// hairlineCoverage of eacp-canvas, the per-pixel work: one thread per item, a
// column of a segment (the rows its band reaches, at most six) or a pixel of
// a rectangle, found by a binary search over the records' first items. A
// whole column's value goes to the pixel's largest and sum by atomic max and
// add, an end column's to its end sum. Items [firstItem, itemEnd) of the
// block's recordCount records; the window's words start at sumsBase.
struct HairlineKernel final : GPU::ComputeProgram
{
    HairlineKernel();

    void define() override;

    GPU::Uniform<GPU::UIntInputBuffer> hairline;
    GPU::Uniform<GPU::AtomicBuffer> sums;

    GPU::Uniform<GPU::UInt> firstItem;
    GPU::Uniform<GPU::UInt> itemEnd;
    GPU::Uniform<GPU::UInt> recordCount;
    GPU::Uniform<GPU::UInt> tableBase;
    GPU::Uniform<GPU::UInt> prefixBase;
    GPU::Uniform<GPU::UInt> recordBase;
    GPU::Uniform<GPU::UInt> canvasWidth;
    GPU::Uniform<GPU::UInt> canvasHeight;
    GPU::Uniform<GPU::UInt> sumsBase;
    GPU::Uniform<GPU::UInt> sumsLeft;
    GPU::Uniform<GPU::UInt> sumsTop;
    GPU::Uniform<GPU::UInt> sumsWidth;
    GPU::Uniform<GPU::UInt> sumsRows;

    EACP_SHADER(hairline,
                sums,
                firstItem,
                itemEnd,
                recordCount,
                tableBase,
                prefixBase,
                recordBase,
                canvasWidth,
                canvasHeight,
                sumsBase,
                sumsLeft,
                sumsTop,
                sumsWidth,
                sumsRows)
};

// One thread per pixel of a rectangle of the canvas (rows from the top).
// Within the window, the coverage is `coverage` from `coverageBase` on, a row of
// windowWidth words after another; outside it the coverage is zero. With
// `coverageIsLines` those words are a lineWord for each column of the window, then
// one for each row from the top, crossed by Canvas::crossedCoverage.
// The clip buffer holds clip slots of one word per pixel, canvas pixel (x, y) at
// clipBase + y * canvasWidth + x, wrapping at 2^32, canvasWidth being the slot's
// width; a clip writes the slot at `clipBase`, and a fill reads it there.
// `sourceClipBase` must address a slot of the same frame in every mode, and
// without a clip both bases must be 0. clipMode: the slot becomes
// the slot at `sourceClipBase` (which may be itself) multiplied by the
// coverage, to nearest. setClipMode: the slot becomes the coverage. paintMode
// and colorMode first multiply the coverage by the clip by `clipRule`; then
// paintMode lands it source-over on
// an alpha target, and colorMode blends `color` (premultiplied RGBA, red in
// the low byte) by `blend`, a blendNumber, into an RGBA target where the
// coverage is not zero. Pixel (x, y) of the canvas is the target's word
// targetBase + y * targetWidth + x, wrapping at 2^32.
// A thin stroke's pixel words (hairlineSumWords each) are those of the window
// at sumsLeft, sumsTop, sumsWidth wide, from sumsBase on: ribbonMode adds the
// coverage to the ribbon sum; with `resolveSums` the coverage is instead the
// stroke's, from its words and the width table at tableBase, which it zeroes.
struct PaintKernelBase : BlendKernelBase
{
    static constexpr unsigned paintMode = 0;
    static constexpr unsigned clipMode = 1;
    static constexpr unsigned setClipMode = 2;
    static constexpr unsigned colorMode = 3;
    static constexpr unsigned ribbonMode = 4;

    static constexpr unsigned noClip = 0;
    static constexpr unsigned clipToNearest = 1;
    static constexpr unsigned clipRoundingDown = 2;

    static constexpr std::uint32_t lineWord(const Canvas::LineCoverage& line)
    {
        return (std::uint32_t) line.plain | ((std::uint32_t) line.widened << 8);
    }

    GPU::Uniform<GPU::UIntInputBuffer> coverage;
    GPU::Uniform<GPU::UIntOutputBuffer> clip;
    GPU::Uniform<GPU::UIntOutputBuffer> target;
    GPU::Uniform<GPU::AtomicBuffer> sums;
    GPU::Uniform<GPU::UIntInputBuffer> hairline;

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
    GPU::Uniform<GPU::UInt> coverageIsLines;
    GPU::Uniform<GPU::UInt> mode;
    GPU::Uniform<GPU::UInt> clipRule;
    GPU::Uniform<GPU::UInt> color;
    GPU::Uniform<GPU::UInt> blend;
    GPU::Uniform<GPU::UInt> clipBase;
    GPU::Uniform<GPU::UInt> sourceClipBase;
    GPU::Uniform<GPU::UInt> resolveSums;
    GPU::Uniform<GPU::UInt> sumsBase;
    GPU::Uniform<GPU::UInt> sumsLeft;
    GPU::Uniform<GPU::UInt> sumsTop;
    GPU::Uniform<GPU::UInt> sumsWidth;
    GPU::Uniform<GPU::UInt> tableBase;
    GPU::Uniform<GPU::UInt> targetBase;
    GPU::Uniform<GPU::UInt> targetWidth;

    EACP_SHADER(coverage,
                clip,
                target,
                sums,
                hairline,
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
                coverageIsLines,
                mode,
                clipRule,
                color,
                blend,
                clipBase,
                sourceClipBase,
                resolveSums,
                sumsBase,
                sumsLeft,
                sumsTop,
                sumsWidth,
                tableBase,
                targetBase,
                targetWidth)

protected:
    struct PixelPlace
    {
        GPU::UInt onCanvas;
        GPU::UInt inTarget;
    };

    // The pixel's coverage, before the clip.
    void definePixel(const std::function<void(const PixelPlace& pixel,
                                              GPU::Var<GPU::UInt>& source)>& paint);
    void applyClip(const GPU::UInt& pixel, GPU::Var<GPU::UInt>& source);
};

// Every mode, colorMode in the basic blends (isBasicBlend).
struct PaintKernel final : PaintKernelBase
{
    PaintKernel();

    void define() override;
};

// colorMode alone, in the other blends.
struct AdvancedPaintKernel final : PaintKernelBase
{
    AdvancedPaintKernel();

    void define() override;
};
} // namespace eacp::CanvasGPU
