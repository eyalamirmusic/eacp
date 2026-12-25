#pragma once

#include "BlendKernels.h"
#include "ComputeCanvas.h"

#include <eacp/Canvas/Gradient.h>
#include <eacp/GPU/GPU.h>

#include <functional>
#include <memory>
#include <string>

namespace eacp::CanvasGPU
{
// A gradient pixel's fixed cost in the coverage kernel's fuel (CoverageCost),
// counted the same way: one per step, 40 per 32-step division. Linear: the cell
// division and a few steps. Radial: the 48-step square root or the 47-step
// quotient, the cell division, and the rest.
namespace GradientCost
{
constexpr std::int64_t linearPixel = 48;
constexpr std::int64_t radialPixel = 128;
} // namespace GradientCost

// The most ramp cells a gradient has, as on the CPU: its ramp takes two words a
// cell, at most 32 MiB. RadialGradientCells has the same bound.
constexpr int largestGradientCells = Canvas::largestGradientCells;

// One gradient draw as the kernels read it: `gradientRecordWords` words in
// the records buffer, at a word offset the dispatch names.
constexpr int gradientRecordWords = 64;

namespace GradientRecord
{
// 0 linear, 1 radial.
constexpr int kind = 0;

// beforeStartBit, afterEndBit, touchingBit, clipBit.
constexpr int flags = 1;
constexpr unsigned beforeStartBit = 1;
constexpr unsigned afterEndBit = 2;
constexpr unsigned touchingBit = 4;
constexpr unsigned clipBit = 8;

// The ramp cell count N.
constexpr int cells = 2;

// The first column the dither tile's columns are counted from and the tile's first
// row from the top (int32 each).
constexpr int originColumn = 3;
constexpr int originRow = 4;

// 0: the column itself; 1: as for constant rows; 2: halved in rows
// halfFirstRow to halfLastRow (from the top), as for constant rows elsewhere.
constexpr int columnMode = 5;
constexpr int halfFirstRow = 6;
constexpr int halfLastRow = 7;

// The global alpha byte, and the Canvas::BlendMode's number.
constexpr int alpha = 8;
constexpr int blend = 9;

// The word of the ramp buffer where this gradient's ramp starts: N + 2 entries
// of two words, (red | green << 16, blue | alpha << 16).
constexpr int rampBase = 10;

// Radial: -1, 0 or 1 (int32).
constexpr int radiusSign = 11;

// Each of these is an int64 as two words, low first. A position below
// lowLimit is before the start, from highLimit up after the end. Radial: a root
// below lowSkip without beforeStart, or from highSkip up without afterEnd, is
// passed over, and so is one with radiusSign * (p - radiusLimit) < 0.
constexpr int lowLimit = 12;
constexpr int highLimit = 14;
constexpr int lowSkip = 16;
constexpr int highSkip = 18;
constexpr int radiusLimit = 20;

// Linear: perColumn, perRow, atOrigin (int64 each, 32 fractional bits). Radial:
// B, Wx, Wy, S, each perColumn, perRow, atOrigin (int64 each, 40 fractional
// bits).
constexpr int coefficients = 22;

// The tile column of originColumn (int32), where the column modes count from: other
// than 0 where the tile starts left of the first column drawn.
constexpr int tileColumn = 46;
} // namespace GradientRecord

// The first words of the ramp buffer: the 16 x 16 dither ranks, four to a word,
// row by row, the first in the low byte.
constexpr int gradientDitherWords = 64;

// A gradient ready for the kernels: its record (rampBase still to be set to
// where its ramp lands), its ramp words, the rectangle of pixels it may touch
// (the clip's pixel box, rows from the top) and its cost per pixel.
struct GradientDraw
{
    Vector<std::uint32_t> record;
    Vector<std::uint32_t> ramp;
    Canvas::PixelBox rect;
    std::int64_t pixelCost = 0;
};

// What preparing a gradient gives: a draw, nothing to draw (as ColorCanvas
// draws nothing), or a gradient the GPU route refuses, with why: radial fields
// that need RadialField::at in doubles. Ramps over largestGradientCells and
// linear positions of 2^61 or more draw nothing, on the CPU too.
struct PreparedGradient
{
    enum class Status
    {
        draws,
        drawsNothing,
        unsupported
    };

    Status status = Status::drawsNothing;
    GradientDraw draw;

    // With a GradientPaint::shadowBox: the gradient's own dithered colours over that
    // box within the bitmap, without clip or global alpha, for a clear target. Their
    // alpha casts the shadow.
    std::optional<GradientDraw> caster;
    std::string reason;
};

// The state a gradient is drawn under: the clip's pixel box
// (Canvas::ColorCanvas::getClipPixelBox), whether the kernel reads the clip's
// coverage, the global alpha and the blend mode.
struct GradientPaint
{
    std::optional<Canvas::PixelBox> clipBox;

    // With a shadow, Canvas::shadowedShapeBox of clipBox, which may leave the bitmap.
    std::optional<Canvas::PixelBox> shadowBox;
    bool clipped = false;
    double globalAlpha = 1.0;
    Canvas::BlendMode mode = Canvas::BlendMode::normal;
};

PreparedGradient prepareLinearGradient(const Vector<Canvas::GradientStop>& stops,
                                       Canvas::Point start,
                                       Canvas::Point end,
                                       Canvas::GradientExtent extent,
                                       const Canvas::Transform& transform,
                                       const GradientPaint& paint,
                                       int width,
                                       int height);

PreparedGradient prepareRadialGradient(const Vector<Canvas::GradientStop>& stops,
                                       Canvas::Point startCentre,
                                       double startRadius,
                                       Canvas::Point endCentre,
                                       double endRadius,
                                       Canvas::GradientExtent extent,
                                       const Canvas::Transform& transform,
                                       const GradientPaint& paint,
                                       int width,
                                       int height);

// The dither ranks as the ramp buffer starts with them.
Vector<std::uint32_t> gradientDitherWordsOf();

// One submission's share of a draw: pixels [first, first + count) of its rect,
// row by row from the top-left.
struct GradientRange
{
    std::int64_t first = 0;
    std::int64_t count = 0;
};

// The draw's pixels in submissions whose pixels, at pixelCost each, add up to
// at most limits.submissionFuel.
Vector<GradientRange> planGradientSubmissions(const GradientDraw& draw,
                                              const CoverageLimits& limits);

// The 32-bit pieces the gradient kernels share: 64- and 128-bit sums, products,
// the rounded square root and quotient, and the cell division, as GPU
// functions. Values are little-endian words; 64-bit ones two's complement.
struct GradientArithmetic
{
    GPU::ShaderFunction<GPU::UInt2(GPU::UInt2, GPU::UInt2)> add64;
    GPU::ShaderFunction<GPU::UInt2(GPU::UInt2, GPU::UInt2)> subtract64;
    GPU::ShaderFunction<GPU::UInt2(GPU::UInt2)> negate64;
    GPU::ShaderFunction<GPU::UInt2(GPU::UInt, GPU::UInt)> multiply32;

    // An int64 times a uint32, wrapping at 2^64 as the CPU's sums do.
    GPU::ShaderFunction<GPU::UInt2(GPU::UInt2, GPU::UInt)> multiplyBy;

    // RadialGradientCells::Affine::at: the coefficients' sum rounded from 40 to
    // 24 fractional bits.
    GPU::ShaderFunction<GPU::UInt2(GPU::UInt4, GPU::UInt2, GPU::UInt, GPU::UInt)>
        affine;

    // The square of an int64 as a 128-bit magnitude.
    GPU::ShaderFunction<GPU::UInt4(GPU::UInt2)> square;
    GPU::ShaderFunction<GPU::UInt4(GPU::UInt4, GPU::UInt4)> add128;
    GPU::ShaderFunction<GPU::UInt4(GPU::UInt4, GPU::UInt4)> subtract128;

    // Canvas::roundedSquareRoot of a value below 2^96, in 48 digit steps.
    GPU::ShaderFunction<GPU::UInt2(GPU::UInt4)> squareRoot;

    // Canvas::roundedQuotient of a value below 2^96 by a divisor below 2^47.
    GPU::ShaderFunction<GPU::UInt2(GPU::UInt4, GPU::UInt2)> quotient;

    // An int64 over a divisor below 2^30, truncated toward zero, for a dividend
    // whose magnitude is below 2^62.
    GPU::ShaderFunction<GPU::UInt2(GPU::UInt2, GPU::UInt)> truncatedDivide;
};

class GradientKernelBase : public BlendKernelBase
{
protected:
    GradientArithmetic defineArithmetic();
};

// ColorCanvas's gradient pixels in 32-bit integers: one thread per pixel of a
// rectangle of the target, a canvas or a layer (rows from the top), the draw's
// record at word `record` of `records`. Per pixel: the clip's coverage, the ramp
// cell, the colour, the dither, the global alpha, and the blend onto `target`
// (premultiplied RGBA, red in the low byte). Fixed work per pixel.
struct GradientPixelKernel : GradientKernelBase
{
    GPU::Uniform<GPU::UIntInputBuffer> records;
    GPU::Uniform<GPU::UIntInputBuffer> ramps;
    GPU::Uniform<GPU::UIntInputBuffer> clip;
    GPU::Uniform<GPU::UIntOutputBuffer> target;

    GPU::Uniform<GPU::UInt> firstPixel;
    GPU::Uniform<GPU::UInt> pixelCount;
    GPU::Uniform<GPU::UInt> canvasWidth;
    GPU::Uniform<GPU::UInt> rectLeft;
    GPU::Uniform<GPU::UInt> rectTop;
    GPU::Uniform<GPU::UInt> rectWidth;
    GPU::Uniform<GPU::UInt> record;

    // The word of `clip` where the bitmap's clip coverage starts, rows of
    // canvasWidth words apart.
    GPU::Uniform<GPU::UInt> clipBase;

    // Pixel (x, y) is word targetBase + y * targetWidth + x of `target`, wrapping at
    // 2^32.
    GPU::Uniform<GPU::UInt> targetBase;
    GPU::Uniform<GPU::UInt> targetWidth;

    EACP_SHADER(records,
                ramps,
                clip,
                target,
                firstPixel,
                pixelCount,
                canvasWidth,
                rectLeft,
                rectTop,
                rectWidth,
                record,
                clipBase,
                targetBase,
                targetWidth)

protected:
    // `blend`: the target's pixel after the dithered source lands on it through
    // the global alpha.
    void definePixel(const std::function<GPU::UInt(const Pixels& pixels,
                                                   const GPU::UInt& alpha)>& blend);
};

// The basic blends (isBasicBlend).
struct GradientKernel final : GradientPixelKernel
{
    GradientKernel();

    void define() override;
};

// Every other blend.
struct AdvancedGradientKernel final : GradientPixelKernel
{
    AdvancedGradientKernel();

    void define() override;
};

// The arithmetic of GradientArithmetic, one case per thread, for tests: eight
// operand words in, four result words out, by `operation`.
struct GradientArithmeticKernel final : GradientKernelBase
{
    static constexpr unsigned affineOperation = 0;
    static constexpr unsigned sidesOperation = 1;
    static constexpr unsigned squareRootOperation = 2;
    static constexpr unsigned quotientOperation = 3;
    static constexpr unsigned divideOperation = 4;

    GradientArithmeticKernel();

    void define() override;

    GPU::Uniform<GPU::UIntInputBuffer> operands;
    GPU::Uniform<GPU::UIntOutputBuffer> results;
    GPU::Uniform<GPU::UInt> operation;
    GPU::Uniform<GPU::UInt> count;

    EACP_SHADER(operands, results, operation, count)
};

// Runs the gradient kernels on the executor or the device over a canvas's pixels and
// clip held on the CPU, one submission per planned range: for tests and
// timings, ahead of drawing on ComputeColorCanvas's own buffers.
class GradientRenderer
{
public:
    GradientRenderer(Backend backend, CoverageLimits limits = CoverageLimits {});
    ~GradientRenderer();

    // `target`: one packed pixel per word, width * height; `clip`: one coverage
    // byte per word, read only when the draw has a clip.
    void draw(const GradientDraw& draw,
              Vector<std::uint32_t>& target,
              const Vector<std::uint32_t>& clip,
              int width,
              int height);

    // Submissions so far, and their seconds from commit to completion.
    int submissions() const { return submissionCount; }
    double seconds() const { return submissionSeconds; }

    struct Engine;

private:
    CoverageLimits limits;
    std::unique_ptr<Engine> engine;
    int submissionCount = 0;
    double submissionSeconds = 0;
};

// Runs GradientArithmeticKernel over `operands` (8 words a case), returning 4
// words a case.
Vector<std::uint32_t> runGradientArithmetic(Backend backend,
                                            unsigned operation,
                                            const Vector<std::uint32_t>& operands);
} // namespace eacp::CanvasGPU
