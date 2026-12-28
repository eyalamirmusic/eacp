#pragma once

#include <eacp/Core/Maths/Maths.h>
#include <eacp/GPU/GPU.h>

#include <cstdint>

namespace ComputeBackendsDemo
{
using namespace eacp;

struct KernelParameters
{
    std::uint32_t elementCount = 0;
    std::uint32_t cost = 1;
    float drive = 1.5f;
};

inline GPU::Float softClip(const GPU::Float& input, const GPU::Float& drive)
{
    auto driven = input * drive;
    return driven / (abs(driven) + 1.0f);
}

// One pass of the heavy kernel, given the output of the pass before it.
inline GPU::Float saturationStage(const GPU::Float& input,
                                  const GPU::Float& shaped,
                                  const GPU::Float& drive)
{
    return tanh(input * drive + sin(shaped) * 0.5f);
}

struct SoftClipKernel final : GPU::ComputeProgram
{
    SoftClipKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, softClip(input[i], drive));
    }

    void setParameters(const KernelParameters& parameters)
    {
        drive = parameters.drive;
    }

    GPU::Uniform<GPU::InputBuffer> input;
    GPU::Uniform<GPU::OutputBuffer> output;
    GPU::Uniform<GPU::Float> drive;
    EACP_SHADER(input, output, drive)
};

struct SaturationKernel final : GPU::ComputeProgram
{
    SaturationKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto dry = var(input[i]);
        auto shaped = var(dry.get());
        auto stage = var(0u);

        loop(stage.get() < stages,
             [&]
             {
                 shaped = saturationStage(dry.get(), shaped.get(), drive);
                 stage += 1u;
             });

        write(output, i, shaped.get());
    }

    void setParameters(const KernelParameters& parameters)
    {
        drive = parameters.drive;
        stages = parameters.cost;
    }

    GPU::Uniform<GPU::InputBuffer> input;
    GPU::Uniform<GPU::OutputBuffer> output;
    GPU::Uniform<GPU::Float> drive;
    GPU::Uniform<GPU::UInt> stages;
    EACP_SHADER(input, output, drive, stages)
};

// A triangular window of 2 * radius + 1 taps, the ends held past the edges.
struct SmoothingKernel final : GPU::ComputeProgram
{
    SmoothingKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto centre = toInt(i);
        auto last = toInt(length) - 1;
        auto reach = toInt(radius);
        auto width = toFloat(radius) + 1.0f;
        auto total = var(0.0f);
        auto offset = var(-reach);

        loop(offset.get() <= reach,
             [&]
             {
                 auto neighbour = min(max(centre + offset.get(), 0), last);
                 auto weight = 1.0f - abs(toFloat(offset.get())) / width;
                 total = total.get() + input[toUInt(neighbour)] * weight;
                 offset += 1;
             });

        write(output, i, total.get() / width);
    }

    void setParameters(const KernelParameters& parameters)
    {
        length = parameters.elementCount;
        radius = parameters.cost;
    }

    GPU::Uniform<GPU::InputBuffer> input;
    GPU::Uniform<GPU::OutputBuffer> output;
    GPU::Uniform<GPU::UInt> length;
    GPU::Uniform<GPU::UInt> radius;
    EACP_SHADER(input, output, length, radius)
};

constexpr auto partialsPerCost = 48u;

// The input ring-modulated by a bank of detuned sine partials, each quieter than
// the one before it. Every block starts the partials at phase zero.
struct OscillatorBankKernel final : GPU::ComputeProgram
{
    OscillatorBankKernel() { compile(); }

    void define() override
    {
        constexpr auto lowestCyclesPerElement = 0.002f;
        constexpr auto partialSpacing = 0.00001f;

        auto i = threadId();
        auto time = toFloat(i);
        auto count = toFloat(partials);
        auto partial = var(0u);
        auto sum = var(0.0f);
        auto totalAmplitude = var(0.0f);

        loop(partial.get() < partials,
             [&]
             {
                 auto index = toFloat(partial.get());
                 auto cycles =
                     time * (index * partialSpacing + lowestCyclesPerElement);
                 auto amplitude = 1.0f - index / count;

                 sum += sin(fract(cycles) * Maths::twoPi) * amplitude;
                 totalAmplitude += amplitude;
                 partial += 1u;
             });

        write(output, i, input[i] * sum.get() / totalAmplitude.get());
    }

    void setParameters(const KernelParameters& parameters)
    {
        partials = parameters.cost * partialsPerCost;
    }

    GPU::Uniform<GPU::InputBuffer> input;
    GPU::Uniform<GPU::OutputBuffer> output;
    GPU::Uniform<GPU::UInt> partials;
    EACP_SHADER(input, output, partials)
};
} // namespace ComputeBackendsDemo
