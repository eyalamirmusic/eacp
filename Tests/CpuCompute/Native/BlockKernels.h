#pragma once

#include "ComponentwiseKernels.h"

namespace CpuComputeTests
{
// Calls of whole-row functions that depend on each other, others that do not, and
// values of several types that live across them.
template <int width>
struct ChainedCallsKernel final : ComputeKernel
{
    ChainedCallsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });
        auto b = makeComponentwiseVector<width>([&](unsigned k)
                                                { return second[i + k]; });
        auto isLow = first[i] < second[i];
        auto position = i * (unsigned) width;

        auto angle = sin(a * gain);
        auto level = exp(angle * b);
        auto product = tanh(level + angle);

        write(chained, position, product * angle + a);
        write(independent, position, cos(a) * exp2(b) + atan2(b, a));
        write(selected, position, select(isLow, pow(abs(a), angle), log(level)));
        write(repeated, position, sin(a * gain) + sin(b));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> chained;
    Uniform<OutputBuffer> independent;
    Uniform<OutputBuffer> selected;
    Uniform<OutputBuffer> repeated;
    Uniform<Float> gain;
    EACP_SHADER(first, second, chained, independent, selected, repeated, gain)
};

// Local variables assigned between calls, in a branch and in a loop, both with
// calls of their own.
struct ReassignedCallsKernel final : ComputeKernel
{
    ReassignedCallsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = first[i];
        auto kept = var(x);
        auto previous = var(sin(kept.get()));

        write(sines, i, previous.get() + tanh(kept.get()));
        kept = kept.get() * 0.5f + previous.get();
        write(reassigned, i, sin(kept.get()));

        ifThen(x < second[i],
               [&]
               {
                   kept = cos(kept.get()) + sin(x);
                   write(someLanes, i, tanh(kept.get()));
               });

        auto step = var(0u);

        loop(step.get() < i % 4u,
             [&]
             {
                 previous = sin(previous.get() + kept.get());
                 step += 1u;
             });

        write(looped, i, exp(-abs(kept.get())) + previous.get() + sin(x));
        write(steps, i, step.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> sines;
    Uniform<OutputBuffer> reassigned;
    Uniform<OutputBuffer> someLanes;
    Uniform<OutputBuffer> looped;
    Uniform<UIntOutputBuffer> steps;
    EACP_SHADER(first, second, sines, reassigned, someLanes, looped, steps)
};

// Calls only in a branch and a loop.
struct NestedCallsKernel final : ComputeKernel
{
    NestedCallsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto total = var(first[i]);
        auto step = var(0u);

        ifThen(total.get() < second[i], [&] { total = sin(total.get()); });

        loop(step.get() < i % 3u,
             [&]
             {
                 total = tanh(total.get() * 1.5f);
                 step += 1u;
             });

        write(output, i, total.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> output;
    EACP_SHADER(first, second, output)
};

// Calls before, inside and after a loop every lane runs `stages` times, of values
// carried from one iteration to the next.
template <int width>
struct UniformLoopCallsKernel final : ComputeKernel
{
    UniformLoopCallsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });
        auto y = makeComponentwiseVector<width>([&](unsigned k)
                                                { return second[i + k]; });
        auto position = i * (unsigned) width;
        auto bias = x * gain;

        auto entry = var(sin(x));
        auto carried = var(y);
        auto stage = var(0u);

        loop(stage.get() < stages,
             [&]
             {
                 auto previous = tanh(carried.get() * gain + entry.get());
                 auto turned = cos(carried.get() + x * y) * toFloat(stage.get());
                 carried = previous + turned + bias;
                 entry = atan2(previous, carried.get() - x * y);
                 stage += 1u;
             });

        write(looped, position, carried.get());
        write(after, position, sin(carried.get() + bias) + entry.get());
        write(steps, i, stage.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> looped;
    Uniform<OutputBuffer> after;
    Uniform<UIntOutputBuffer> steps;
    Uniform<Float> gain;
    Uniform<UInt> stages;
    EACP_SHADER(first, second, looped, after, steps, gain, stages)
};

// Loops of calls inside one another, around stores, a branch, and a loop that each
// lane leaves in its own time.
struct NestedLoopCallsKernel final : ComputeKernel
{
    NestedLoopCallsKernel() { compile(); }

    static constexpr auto rowCount = 3u;

    void define() override
    {
        auto i = threadId();
        auto x = first[i];
        auto y = second[i];
        auto total = var(x);
        auto row = var(0u);

        loop(row.get() < rowCount,
             [&]
             {
                 auto bias = sin(x + toFloat(row.get()));
                 auto column = var(0u);

                 loop(column.get() < columns + row.get(),
                      [&]
                      {
                          auto offset = bias * toFloat(column.get());
                          total = cos(total.get() + offset) + total.get();
                          ifThen(total.get() < y,
                                 [&] { total = total.get() * 0.5f + 1.0f; });
                          column += 1u;
                      });

                 auto count = var(0u);

                 loop(count.get() < i % 3u,
                      [&]
                      {
                          total = total.get() - 0.125f * toFloat(row.get());
                          count += 1u;
                      });

                 write(rows, i * rowCount + row.get(), tanh(total.get()));
                 write(rows, i * rowCount + row.get(), total.get() + bias);
                 row += 1u;
             });

        write(output, i, exp(-abs(total.get())) + sin(x));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> rows;
    Uniform<OutputBuffer> output;
    Uniform<UInt> columns;
    EACP_SHADER(first, second, rows, output, columns)
};

// The loop's continuing block advances its counter and ends it.
struct ContinuingLoopCallsKernel final : ComputeKernel
{
    ContinuingLoopCallsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto total = var(first[i]);
        auto phase = var(second[i]);
        auto step = var(0);

        loop(
            step.get() < 5,
            [&] { total = total.get() + sin(phase.get()); },
            [&]
            {
                phase = exp2(phase.get() * 0.5f);
                step += 1;
                breakLoopIf(step.get() >= limit);
            });

        write(output, i, total.get() * phase.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> output;
    Uniform<Int> limit;
    EACP_SHADER(first, second, output, limit)
};

// Reads back what it stored on either side of a call.
struct InPlaceCallsKernel final : ComputeKernel
{
    InPlaceCallsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(samples, i, first[i] * 0.5f);
        write(samples, i, sin(samples[i]) + second[i]);
        write(output, i, tanh(samples[i]));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> samples;
    Uniform<OutputBuffer> output;
    EACP_SHADER(first, second, samples, output)
};

// Its only buffer, each thread keeping to its own element: read before and after
// stores around calls, in a branch, and in and after a loop every lane runs
// `stages` times.
struct OwnElementCallsKernel final : ComputeKernel
{
    OwnElementCallsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto original = var(samples[i]);

        write(samples, i, sin(samples[i]) + samples[i] * 0.5f);
        write(samples, i, tanh(samples[i]) - original.get() * 0.25f);

        ifThen(samples[i] < 0.0f,
               [&] { write(samples, i, cos(samples[i]) + original.get()); });

        auto before = var(samples[i]);
        auto stage = var(0u);

        loop(stage.get() < stages,
             [&]
             {
                 auto turned = sin(samples[i] + toFloat(stage.get()));
                 write(samples, i, turned + before.get());
                 before = exp(-abs(samples[i]));
                 stage += 1u;
             });

        write(samples, i, atan2(samples[i], original.get()) + before.get());
    }

    Uniform<OutputBuffer> samples;
    Uniform<UInt> stages;
    EACP_SHADER(samples, stages)
};

// Reads the element the next thread stores.
struct NeighbourCallsKernel final : ComputeKernel
{
    NeighbourCallsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(samples, i, sin(samples[i + 1u]) + tanh(samples[i]));
    }

    Uniform<OutputBuffer> samples;
    EACP_SHADER(samples)
};
} // namespace CpuComputeTests
