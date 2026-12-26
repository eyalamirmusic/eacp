#pragma once

#include <eacp/GPU/Codegen/ComputeKernel.h>

namespace CpuComputeTests
{
using namespace eacp::GPU;

// Each element is the target of one atomic, which several threads run on most of
// them and some at an index past the end.
struct AtomicKernel final : ComputeKernel
{
    AtomicKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = asUInt(first[i]);
        auto y = asUInt(second[i]);

        auto total = atomicAdd(sums, x, y | 1u);
        atomicXor(toggles, y % 40u, x);

        auto seen = var(total);
        ifThen(
            y % 3u != 0u,
            [&]
            {
                auto left = atomicSub(differences, x % 50u, toInt(y));
                seen += toUInt(left);
                atomicAnd(combined, i / 3u * 2u, y);
            },
            [&]
            {
                atomicOr(combined, x % 7u * 2u + 1u, y);
                seen = atomicExchange(latest, y % 90u, i);
            });
        write(before, i, seen.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<AtomicBuffer> sums;
    Uniform<AtomicBuffer> toggles;
    Uniform<IntAtomicBuffer> differences;
    Uniform<AtomicBuffer> combined;
    Uniform<AtomicBuffer> latest;
    Uniform<UIntOutputBuffer> before;
    EACP_SHADER(first, second, sums, toggles, differences, combined, latest, before)
};

struct AtomicLoadKernel final : ComputeKernel
{
    AtomicLoadKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = asUInt(first[i]);
        auto y = asUInt(second[i]);

        write(everyLane, i, counts.load(x) + counts.load(i));
        ifThen(y % 3u == 1u,
               [&]
               {
                   write(someLanes, i, offsets.load(y % 250u) - 1);
                   write(copies, x, counts.load(i));
               });
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<AtomicBuffer> counts;
    Uniform<IntAtomicBuffer> offsets;
    Uniform<UIntOutputBuffer> everyLane;
    Uniform<IntOutputBuffer> someLanes;
    Uniform<AtomicBuffer> copies;
    EACP_SHADER(first, second, counts, offsets, everyLane, someLanes, copies)
};

struct VectorKernel final : ComputeKernel
{
    VectorKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = asUInt(first[i]);
        auto y = asUInt(second[i]);

        auto pair = first.read2(i);
        auto wide = float4(pair, first[i], gain);
        auto turning = var(wide);
        auto narrow = var(second.read3(x));

        ifThen(
            y % 2u == 0u,
            [&]
            {
                turning = turning.get().wzyx();
                narrow = second.read3(x % 600u);
            },
            [&]
            {
                turning = first.read4(y);
                narrow = turning.get().zxy();
            });
        turning = float4(turning.get().y(), narrow.get());

        write(mixed, i, turning.get().x() + narrow.get().z() * wide.w());
        write(quads, i, turning.get());
        write2(pairs, i, float2(narrow.get().y(), pair.x()));

        ifThen(x % 5u < 3u,
               [&]
               {
                   write4(someQuads, i, turning.get());
                   write3(someTriples, x % 100u, narrow.get());
                   write(someTriples, 100u + i, wide.xyz());
               });
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> mixed;
    Uniform<OutputBuffer> quads;
    Uniform<OutputBuffer> pairs;
    Uniform<OutputBuffer> someQuads;
    Uniform<OutputBuffer> someTriples;
    Uniform<Float> gain;
    EACP_SHADER(first, second, mixed, quads, pairs, someQuads, someTriples, gain)
};

// Several threads store to one element and some indices are past the end; the
// last two outputs are read back where only the reading thread stores.
struct ScatterKernel final : ComputeKernel
{
    ScatterKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = first[i];
        auto x = asUInt(a);
        auto y = asUInt(second[i]);

        write(everyLane, x, a);
        write(few, y % 11u, toInt(i));
        ifThen(y % 4u != 1u, [&] { write(someLanes, (x + y) % 2000u, y); });

        write(moved, i + 3u, a);
        write(moved, i + 3u, moved[i + 3u] * 0.5f);
        write(replaced, i ^ 1u, x);
        ifThen(x % 3u == 0u,
               [&]
               {
                   write(replaced, i ^ 1u, replaced[i ^ 1u] + 5u);
                   write(moved, i + 3u, moved[i + 3u] + toFloat(replaced[i ^ 1u]));
               });
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> everyLane;
    Uniform<IntOutputBuffer> few;
    Uniform<UIntOutputBuffer> someLanes;
    Uniform<OutputBuffer> moved;
    Uniform<UIntOutputBuffer> replaced;
    EACP_SHADER(first, second, everyLane, few, someLanes, moved, replaced)
};
} // namespace CpuComputeTests
