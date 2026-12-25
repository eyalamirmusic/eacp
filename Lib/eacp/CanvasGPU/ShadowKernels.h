#pragma once

#include "ComputeCanvas.h"

#include <eacp/Canvas/Shadow.h>
#include <eacp/GPU/GPU.h>

#include <functional>
#include <optional>

namespace eacp::CanvasGPU
{
// One direction of a blur, one thread per word of the output, rows of `width` from
// `outputBase` on. A word's line and its place along it are its row and column, or
// with `alongColumns` its column and row. It weighs the source's words from
// centre + place - reach to centre + place + reach that lie in [sourceStart,
// sourceEnd): word i of a line is sourceBase + i * alongStep + line * lineStep,
// wrapping at 2^32.
struct BlurPass
{
    bool alongColumns = false;
    std::uint32_t width = 1;
    std::int64_t count = 0;
    std::uint32_t outputBase = 0;
    std::uint32_t reach = 0;
    std::uint32_t weightBase = 0;
    std::uint32_t centre = 0;
    std::uint32_t sourceStart = 0;
    std::uint32_t sourceEnd = 0;
    std::uint32_t sourceBase = 0;
    std::uint32_t alongStep = 1;
    std::uint32_t lineStep = 1;

    // The source's 8-bit value starts at this bit of its word.
    std::uint32_t sourceShift = 0;

    // The work of one thread, in units of CoverageLimits::submissionFuel.
    std::int64_t threadCost(const CoverageLimits& limits) const;

    void moveCoverage(std::uint32_t words);
};

// A caster's pixels: canvas pixel (x, y) is word base + y * width + x, wrapping at
// 2^32, its coverage from bit `shift` on, 0 outside `ink`.
struct CasterPixels
{
    std::uint32_t base = 0;
    std::uint32_t width = 0;
    std::uint32_t shift = 0;
    Canvas::PixelBox ink;
};

// Canvas::castShadow as passes over a buffer of coverage words: the rows, read from
// the caster, then the columns, read from the rows' output. A shadow without blur
// has the first alone.
struct ShadowPlan
{
    BlurPass rows;
    std::optional<BlurPass> columns;

    // The pixels that may be lit, their coverage row by row from `coverageBase`
    // on, and the coverage words both passes write.
    Canvas::PixelBox lit;
    std::uint32_t coverageBase = 0;
    std::int64_t coverageWords = 0;
};

// nullopt when no pixel of `landing` can be lit.
std::optional<ShadowPlan> planShadow(const CasterPixels& caster,
                                     const Canvas::ShadowShift& shift,
                                     const Vector<int>& weights,
                                     const Canvas::PixelBox& landing);

struct BlurKernelBase : GPU::ComputeProgram
{
    GPU::Uniform<GPU::UIntInputBuffer> weights;
    GPU::Uniform<GPU::UIntOutputBuffer> coverage;

    GPU::Uniform<GPU::UInt> firstPixel;
    GPU::Uniform<GPU::UInt> pixelCount;
    GPU::Uniform<GPU::UInt> width;
    GPU::Uniform<GPU::UInt> outputBase;
    GPU::Uniform<GPU::UInt> reach;
    GPU::Uniform<GPU::UInt> weightBase;
    GPU::Uniform<GPU::UInt> centre;
    GPU::Uniform<GPU::UInt> sourceStart;
    GPU::Uniform<GPU::UInt> sourceEnd;
    GPU::Uniform<GPU::UInt> sourceBase;
    GPU::Uniform<GPU::UInt> alongStep;
    GPU::Uniform<GPU::UInt> lineStep;
    GPU::Uniform<GPU::UInt> sourceShift;

    // The threads from `first` on.
    void setPass(const BlurPass& pass, std::int64_t first, std::int64_t end);

protected:
    using Read = std::function<GPU::UInt(const GPU::UInt& word)>;

    void defineBlur(bool alongColumns, const Read& read);
};

// From a buffer of its own into the coverage words.
struct RowBlurKernel final : BlurKernelBase
{
    RowBlurKernel();

    void define() override;

    GPU::Uniform<GPU::UIntInputBuffer> source;

    EACP_SHADER(weights,
                coverage,
                source,
                firstPixel,
                pixelCount,
                width,
                outputBase,
                reach,
                weightBase,
                centre,
                sourceStart,
                sourceEnd,
                sourceBase,
                alongStep,
                lineStep,
                sourceShift)
};

// From the coverage words into others of them.
struct ColumnBlurKernel final : BlurKernelBase
{
    ColumnBlurKernel();

    void define() override;

    EACP_SHADER(weights,
                coverage,
                firstPixel,
                pixelCount,
                width,
                outputBase,
                reach,
                weightBase,
                centre,
                sourceStart,
                sourceEnd,
                sourceBase,
                alongStep,
                lineStep,
                sourceShift)
};

// Canvas::castShadow on the kernels.
Canvas::Mask runShadow(Backend backend,
                       const Canvas::Mask& caster,
                       const Canvas::PixelBox& casterBox,
                       const Canvas::ShadowShift& shift,
                       const Vector<int>& weights,
                       const Canvas::PixelBox& landing,
                       const Canvas::PixelBox& frame);
} // namespace eacp::CanvasGPU
