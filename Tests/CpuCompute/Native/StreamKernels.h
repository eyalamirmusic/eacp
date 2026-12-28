#pragma once

#include <eacp/GPU/Codegen/ComputeKernel.h>

namespace CpuComputeTests
{
using namespace eacp::GPU;

struct CrossfadeKernel final : ComputeKernel
{
    CrossfadeKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto mixed = mix(toneA[i], toneB[i], blend);
        auto shaped = mixed / (abs(mixed) + 1.0f);
        write(output, i, shaped * gain);
    }

    Uniform<InputBuffer> toneA;
    Uniform<InputBuffer> toneB;
    Uniform<OutputBuffer> output;
    Uniform<Float> blend;
    Uniform<Float> gain;
    EACP_SHADER(toneA, toneB, output, blend, gain)
};

struct SmoothKernel final : ComputeKernel
{
    SmoothKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto previous = input[(i + length - 1u) % length];
        auto next = input[(i + 1u) % length];
        write(output, i, (previous + input[i] + next) / 3.0f);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<UInt> length;
    EACP_SHADER(input, output, length)
};

struct OscillatorKernel final : ComputeKernel
{
    OscillatorKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, sin(phases[i]) * gain);
    }

    Uniform<InputBuffer> phases;
    Uniform<OutputBuffer> output;
    Uniform<Float> gain;
    EACP_SHADER(phases, output, gain)
};

template <typename Sample, typename Amount>
auto saturated(const Sample& dry,
               const Amount& drive,
               const Amount& wetness,
               const Amount& gain)
{
    auto curved = dry + dry * dry * dry * 0.25f;
    auto wet = tanh(curved * drive);
    auto limited = wet / (abs(wet) * 0.1f + 1.0f);
    return mix(dry, limited, wetness) * gain;
}

struct SaturatorKernel final : ComputeKernel
{
    SaturatorKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto dry = input[i];
        write(output, i, saturated(dry, drive, wetness, gain));
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> drive;
    Uniform<Float> wetness;
    Uniform<Float> gain;
    EACP_SHADER(input, output, drive, wetness, gain)
};

struct InPlaceSaturatorKernel final : ComputeKernel
{
    InPlaceSaturatorKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto dry = samples[i];
        write(samples, i, saturated(dry, drive, wetness, gain));
    }

    Uniform<OutputBuffer> samples;
    Uniform<Float> drive;
    Uniform<Float> wetness;
    Uniform<Float> gain;
    EACP_SHADER(samples, drive, wetness, gain)
};

// Each stage shapes the input again by the stage before it.
struct StagedSaturatorKernel final : ComputeKernel
{
    StagedSaturatorKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto dry = var(input[i]);
        auto shaped = var(dry.get());
        auto stage = var(0u);

        loop(stage.get() < stages,
             [&]
             {
                 shaped = tanh(dry.get() * drive + sin(shaped.get()) * 0.5f);
                 stage += 1u;
             });

        write(output, i, shaped.get());
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> drive;
    Uniform<UInt> stages;
    EACP_SHADER(input, output, drive, stages)
};

// Each sine an octave below the last.
struct SubharmonicsKernel final : ComputeKernel
{
    SubharmonicsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto phase = var(phases[i]);
        auto total = var(0.0f);
        auto octave = var(0u);

        loop(octave.get() < 4u,
             [&]
             {
                 total = total.get() + sin(phase.get());
                 phase = phase.get() * 0.5f;
                 octave += 1u;
             });

        write(output, i, total.get() * gain);
    }

    Uniform<InputBuffer> phases;
    Uniform<OutputBuffer> output;
    Uniform<Float> gain;
    EACP_SHADER(phases, output, gain)
};
} // namespace CpuComputeTests
