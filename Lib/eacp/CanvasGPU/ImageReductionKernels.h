#pragma once

#include "ComputeCanvas.h"

#include <eacp/Canvas/ImageReduction.h>
#include <eacp/GPU/GPU.h>

#include <functional>

namespace eacp::CanvasGPU
{
// One axis of a Canvas::AxisReduction on packed premultiplied pixels, one thread per
// word of the output, rows of `width` from `outputBase` on. A word's place along the
// axis and its line are its column and row, or with `alongRows` its row and column.
// Sample i of a line is the source's word sourceBase + i * alongStep + line *
// lineStep.
struct ReductionPass
{
    // Of each reduced sample: its first sample, their count and the first's weight,
    // counted from `weightBase`.
    static constexpr int wordsPerSpan = 3;

    bool alongRows = false;
    bool raisesAlpha = false;
    std::uint32_t width = 1;
    std::int64_t count = 0;
    std::uint32_t outputBase = 0;
    std::uint32_t spanBase = 0;
    std::uint32_t weightBase = 0;
    std::uint32_t sourceBase = 0;
    std::uint32_t alongStep = 1;
    std::uint32_t lineStep = 1;
    int largestSpan = 1;

    // The work of one thread, in units of CoverageLimits::submissionFuel.
    std::int64_t threadCost(const CoverageLimits& limits) const;
};

// Adds the spans and weights of a reduction, its samples counted from `firstSample`,
// to `words` and points the pass at them.
void addReductionTables(Vector<std::uint32_t>& words,
                        ReductionPass& pass,
                        const Canvas::AxisReduction& reduction,
                        int firstSample);

struct ReductionKernelBase : GPU::ComputeProgram
{
    GPU::Uniform<GPU::UIntInputBuffer> uploaded;
    GPU::Uniform<GPU::UIntOutputBuffer> reduced;

    GPU::Uniform<GPU::UInt> firstPixel;
    GPU::Uniform<GPU::UInt> pixelCount;
    GPU::Uniform<GPU::UInt> width;
    GPU::Uniform<GPU::UInt> alongRows;
    GPU::Uniform<GPU::UInt> raisesAlpha;
    GPU::Uniform<GPU::UInt> outputBase;
    GPU::Uniform<GPU::UInt> spanBase;
    GPU::Uniform<GPU::UInt> weightBase;
    GPU::Uniform<GPU::UInt> sourceBase;
    GPU::Uniform<GPU::UInt> alongStep;
    GPU::Uniform<GPU::UInt> lineStep;

    EACP_SHADER(uploaded,
                reduced,
                firstPixel,
                pixelCount,
                width,
                alongRows,
                raisesAlpha,
                outputBase,
                spanBase,
                weightBase,
                sourceBase,
                alongStep,
                lineStep)

    // The threads from `first` on.
    void setPass(const ReductionPass& pass, std::int64_t first, std::int64_t end);

protected:
    using Read = std::function<GPU::UInt(const GPU::UInt& word)>;

    void defineReduction(const Read& read);
};

// From the uploaded words, pixels of straight alpha.
struct FirstReductionKernel final : ReductionKernelBase
{
    FirstReductionKernel();

    void define() override;
};

// From the reduced words into others of them.
struct SecondReductionKernel final : ReductionKernelBase
{
    SecondReductionKernel();

    void define() override;
};
} // namespace eacp::CanvasGPU
