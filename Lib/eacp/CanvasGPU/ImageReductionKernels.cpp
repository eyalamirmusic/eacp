#include "ImageReductionKernels.h"

#include "BlendKernels.h"

#include <algorithm>
#include <array>

namespace eacp::CanvasGPU
{
using namespace GPU;

namespace
{
constexpr auto samplesPerFuel = 4;
constexpr auto weightBits = 14u;
constexpr auto halfWeight = 1u << (weightBits - 1u);

UInt channelOf(const UInt& pixel, int channel)
{
    return (pixel >> (8u * (unsigned) channel)) & 255u;
}

// The clamped average of a sum in 16384ths whose bits are a two's complement int.
UInt averageOf(const UInt& sum)
{
    auto average = sum >> weightBits;
    auto isNegative = (sum >> 31u) != 0u;
    return select(isNegative, 0u, select(average > 255u, 255u, average));
}
} // namespace

std::int64_t ReductionPass::threadCost(const CoverageLimits& limits) const
{
    return std::min<std::int64_t>(1 + largestSpan / samplesPerFuel,
                                  limits.submissionFuel);
}

void addReductionTables(Vector<std::uint32_t>& words,
                        ReductionPass& pass,
                        const Canvas::AxisReduction& reduction,
                        int firstSample)
{
    pass.largestSpan = reduction.largestSpan();
    pass.spanBase = (std::uint32_t) words.size();

    for (const auto& span: reduction.getSpans())
        for (auto value: {span.first - firstSample, span.count, span.firstWeight})
            words.add((std::uint32_t) value);

    pass.weightBase = (std::uint32_t) words.size();

    for (auto weight: reduction.getWeights())
        words.add((std::uint32_t) (std::int32_t) weight);
}

void ReductionKernelBase::setPass(const ReductionPass& pass,
                                  std::int64_t first,
                                  std::int64_t end)
{
    firstPixel = (unsigned) first;
    pixelCount = (unsigned) end;
    width = pass.width;
    alongRows = pass.alongRows ? 1u : 0u;
    raisesAlpha = pass.raisesAlpha ? 1u : 0u;
    outputBase = pass.outputBase;
    spanBase = pass.spanBase;
    weightBase = pass.weightBase;
    sourceBase = pass.sourceBase;
    alongStep = pass.alongStep;
    lineStep = pass.lineStep;
}

void ReductionKernelBase::defineReduction(const Read& read)
{
    auto thread = var(threadId() + firstPixel);
    auto index = var(select(thread.get() < pixelCount, thread.get(), firstPixel));

    auto reducePixel = [&]
    {
        auto column = var(index.get() % width);
        auto row = var(index.get() / width);
        auto along = var(select(alongRows != 0u, row.get(), column.get()));
        auto line = var(select(alongRows != 0u, column.get(), row.get()));
        auto span =
            var(spanBase + along.get() * (unsigned) ReductionPass::wordsPerSpan);
        auto first = var(uploaded[span.get()]);
        auto weightAt = var(weightBase + uploaded[span.get() + 2u]);
        auto weightsEnd = var(weightAt.get() + uploaded[span.get() + 1u]);
        auto word =
            var(sourceBase + first.get() * alongStep + line.get() * lineStep);
        auto red = var(unsignedInteger(halfWeight));
        auto green = var(unsignedInteger(halfWeight));
        auto blue = var(unsignedInteger(halfWeight));
        auto alpha = var(unsignedInteger(halfWeight));

        auto addWeighted = [&]
        {
            auto pixel = var(read(word.get()));
            auto weight = var(uploaded[weightAt.get()]);
            red = red.get() + channelOf(pixel.get(), 0) * weight.get();
            green = green.get() + channelOf(pixel.get(), 1) * weight.get();
            blue = blue.get() + channelOf(pixel.get(), 2) * weight.get();
            alpha = alpha.get() + channelOf(pixel.get(), 3) * weight.get();
            word = word.get() + alongStep;
            weightAt = weightAt.get() + 1u;
        };
        loop(weightAt.get() < weightsEnd.get(), addWeighted);

        red = averageOf(red.get());
        green = averageOf(green.get());
        blue = averageOf(blue.get());
        alpha = averageOf(alpha.get());

        auto raiseAlpha = [&]
        {
            for (auto* colour: {&red, &green, &blue})
                alpha =
                    select(colour->get() > alpha.get(), colour->get(), alpha.get());
        };
        ifThen(raisesAlpha != 0u, raiseAlpha);
        write(reduced,
              outputBase + index.get(),
              red.get() | (green.get() << 8u) | (blue.get() << 16u)
                  | (alpha.get() << 24u));
    };
    ifThen(thread.get() < pixelCount, reducePixel);
}

FirstReductionKernel::FirstReductionKernel()
{
    compile();
}

void FirstReductionKernel::define()
{
    auto readUploaded = [&](const UInt& word) -> UInt
    {
        auto straight = var(uploaded[word]);
        return premultiplied(straight.get());
    };
    defineReduction(readUploaded);
}

SecondReductionKernel::SecondReductionKernel()
{
    compile();
}

void SecondReductionKernel::define()
{
    auto readReduced = [&](const UInt& word) -> UInt { return reduced[word]; };
    defineReduction(readReduced);
}
} // namespace eacp::CanvasGPU
