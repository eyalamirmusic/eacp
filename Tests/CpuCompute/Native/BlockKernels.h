#pragma once

#include <eacp/GPU/Codegen/ComputeKernel.h>

namespace CpuComputeTests
{
using namespace eacp::GPU;

// Array functions of the results of others, four deep, and values of each type
// that a loop before a call computes and one after it reads.
struct StagedKernel final : ComputeKernel
{
    StagedKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = first[i];
        auto b = second[i];
        auto x = asUInt(a);
        auto y = toInt(b);
        auto isLess = a < b;

        write(nested, i, sin(exp(cos(log(abs(a))))));

        auto running = var(sin(b));
        running = running.get() * a + exp2(running.get());
        running = running.get() + atan(running.get()) * toFloat(i % 7u);
        write(reused, i, running.get() - a * b);

        write(chosen, i, select(isLess, tan(a), log2(b)) + toFloat(isLess));

        auto turns = toUInt(tanh(a) * 100.0f) * 3u;
        write(unsigneds, i, (x ^ turns) + (x >> 3u) + i);

        auto rounds = toInt(cos(b) * 9.0f);
        write(signeds, i, y * rounds - y + toInt(i));
        write(copied, i + 3u, log10(a));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> nested;
    Uniform<OutputBuffer> reused;
    Uniform<OutputBuffer> chosen;
    Uniform<UIntOutputBuffer> unsigneds;
    Uniform<IntOutputBuffer> signeds;
    Uniform<OutputBuffer> copied;
    EACP_SHADER(first, second, nested, reused, chosen, unsigneds, signeds, copied)
};

// Arguments that are buffers' values, results, components, uniforms, constants
// and one value twice. Members have the names of the generated code's own
// variables.
struct TwoArgumentKernel final : ComputeKernel
{
    TwoArgumentKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = first[i];
        auto b = second[i];
        auto size = abs(a);

        write(ofValues, i, pow(size, b) + atan2(a, b) * size);
        write(ofResults, i, atan2(sin(a), pow(exp(-size), sin(b))));
        write(ofUniforms, i, pow(size, count) + atan2(count, b) + pow(lane, a));
        write(blockLength, i, pow(size, 2.5f) * atan2(-1.0f, a));
        write(activeThreads, i, pow(size, size) + pow(first[i + 1u], first[i + 2u]));
        write(ofComponents, i, atan2(float3(a, b, size), float3(b, sin(a), count)));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> ofValues;
    Uniform<OutputBuffer> ofResults;
    Uniform<OutputBuffer> ofUniforms;
    Uniform<OutputBuffer> blockLength;
    Uniform<OutputBuffer> activeThreads;
    Uniform<OutputBuffer> ofComponents;
    Uniform<Float> count;
    Uniform<Float> lane;
    EACP_SHADER(first,
                second,
                ofValues,
                ofResults,
                ofUniforms,
                blockLength,
                activeThreads,
                ofComponents,
                count,
                lane)
};

struct VectorStagesKernel final : ComputeKernel
{
    VectorStagesKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto position = first.read3(i);
        auto other = float3(second[i], first[i], gain);
        auto waves = sin(position);
        auto unit = normalize(waves);

        write(units, i, unit);
        write(turned, i, reflect(exp(-abs(unit)), other) + position);

        auto moved = var(other);
        moved = cross(moved.get(), waves);
        moved = moved.get() + cos(moved.get().zxy()) * length(position);
        write(crossed, i, moved.get());
        write(lengths, i, length(waves) + dot(position, other));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> units;
    Uniform<OutputBuffer> turned;
    Uniform<OutputBuffer> crossed;
    Uniform<OutputBuffer> lengths;
    Uniform<Float> gain;
    EACP_SHADER(first, second, units, turned, crossed, lengths, gain)
};

// Reads each element before storing to it.
struct InPlaceKernel final : ComputeKernel
{
    InPlaceKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto before = var(state[i]);
        write(output, i, before.get() + cos(before.get()));
        write(state, i, before.get() * exp(-abs(first[i])) + sin(second[i]));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> state;
    Uniform<OutputBuffer> output;
    EACP_SHADER(first, second, state, output)
};

// Reads an element again after storing to it.
struct ReadBackKernel final : ComputeKernel
{
    ReadBackKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(state, i, sin(first[i]) + state[i]);
        write(output, i, exp(state[i]) * second[i]);
        write(state, i, cos(state[i]));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> state;
    Uniform<OutputBuffer> output;
    EACP_SHADER(first, second, state, output)
};

// Reads an output it never stores to after storing to another one, which can be
// bound to the same memory.
struct SharedOutputKernel final : ComputeKernel
{
    SharedOutputKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(stored, i, first[i] + second[i]);
        write(output, i, exp(state[i]));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> state;
    Uniform<OutputBuffer> stored;
    Uniform<OutputBuffer> output;
    EACP_SHADER(first, second, state, stored, output)
};
} // namespace CpuComputeTests
