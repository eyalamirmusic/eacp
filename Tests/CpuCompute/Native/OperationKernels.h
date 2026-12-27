#pragma once

#include <eacp/GPU/Codegen/ComputeKernel.h>

namespace CpuComputeTests
{
using namespace eacp::GPU;

// Integers arrive as the bits of the floats in first and second.
struct UnsignedKernel final : ComputeKernel
{
    UnsignedKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = asUInt(first[i]);
        auto b = asUInt(second[i]);

        write(arithmetic, i, a * b + (a - b) * 3u);
        write(bitwise, i, (a & b) ^ (a | ~b));
        write(shifts, i, (a << b) ^ (a >> b) ^ (a >> 7u) ^ (b << 35u));
        write(divisions, i, a / 7u + b % divisor + a / divisor + b % 16u);
        write(bounded, i, min(a, b) * 5u + max(a, i));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<UIntOutputBuffer> arithmetic;
    Uniform<UIntOutputBuffer> bitwise;
    Uniform<UIntOutputBuffer> shifts;
    Uniform<UIntOutputBuffer> divisions;
    Uniform<UIntOutputBuffer> bounded;
    Uniform<UInt> divisor;
    EACP_SHADER(
        first, second, arithmetic, bitwise, shifts, divisions, bounded, divisor)
};

struct SignedKernel final : ComputeKernel
{
    SignedKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = toInt(asUInt(first[i]));
        auto b = toInt(asUInt(second[i]));

        write(arithmetic, i, -a * b + (a - b) * offset);
        write(bitwise, i, (a & b) ^ (a | ~b));
        write(shifts, i, (a << b) ^ (a >> b) ^ (a >> 7) ^ (b << 3));
        write(bounded, i, min(a, b) * 5 + max(a, -2147483647 - 1) + abs(b));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<IntOutputBuffer> arithmetic;
    Uniform<IntOutputBuffer> bitwise;
    Uniform<IntOutputBuffer> shifts;
    Uniform<IntOutputBuffer> bounded;
    Uniform<Int> offset;
    EACP_SHADER(first, second, arithmetic, bitwise, shifts, bounded, offset)
};

struct SelectionKernel final : ComputeKernel
{
    SelectionKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = first[i];
        auto b = second[i];
        auto x = asUInt(a);
        auto y = asUInt(b);
        auto p = toInt(x);
        auto q = toInt(y);

        auto isBetween = a >= -1.0f && a <= limit;
        auto isOutside = a != b || !(a > b);
        write(floats, i, select(isBetween, a, select(a < b, b, limit)));
        write(floatEquals, i, toFloat(a == b) + toFloat(isOutside) * 0.5f);
        write(unsigneds,
              i,
              select(x < y, x, y) ^ select(x >= y, x + 1u, y)
                  ^ select(x == y || x > 9u, i, select(x <= y, y, x)));
        write(signeds,
              i,
              select(p < q, p, q) ^ select(p >= q, p + 1, q)
                  ^ (toInt(p != q) - select(p <= q, p, select(p > q, q, 7))));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> floats;
    Uniform<OutputBuffer> floatEquals;
    Uniform<UIntOutputBuffer> unsigneds;
    Uniform<IntOutputBuffer> signeds;
    Uniform<Float> limit;
    EACP_SHADER(first, second, floats, floatEquals, unsigneds, signeds, limit)
};

// foldable's NaNs may have the bits of either operand's: a compiler turns b - -a
// into b + a, and -a + b into b - a.
struct RoundingKernel final : ComputeKernel
{
    RoundingKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = first[i];
        auto b = second[i];

        write(bounded, i, min(a, b));
        write(greatest, i, max(a, b));
        write(rounded, i, floor(a) - ceil(b));
        write(combined, i, mix(a, abs(b), 0.0625f) * 1.0e-30f);
        write(negated, i, -a);
        write(foldable, i, mix(-a, abs(b), 0.0625f));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> bounded;
    Uniform<OutputBuffer> greatest;
    Uniform<OutputBuffer> rounded;
    Uniform<OutputBuffer> combined;
    Uniform<OutputBuffer> negated;
    Uniform<OutputBuffer> foldable;
    EACP_SHADER(
        first, second, bounded, greatest, rounded, combined, negated, foldable)
};

struct TrigonometryKernel final : ComputeKernel
{
    TrigonometryKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = first[i];

        write(sines, i, sin(a));
        write(cosines, i, cos(a));
        write(tangents, i, tan(a));
        write(arctangents, i, atan(a));
        write(angles, i, atan2(a, second[i]));
        write(hyperbolicTangents, i, tanh(a));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> sines;
    Uniform<OutputBuffer> cosines;
    Uniform<OutputBuffer> tangents;
    Uniform<OutputBuffer> arctangents;
    Uniform<OutputBuffer> angles;
    Uniform<OutputBuffer> hyperbolicTangents;
    EACP_SHADER(first,
                second,
                sines,
                cosines,
                tangents,
                arctangents,
                angles,
                hyperbolicTangents)
};

struct ExponentialKernel final : ComputeKernel
{
    ExponentialKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = first[i];

        write(exponentials, i, exp(a));
        write(powersOfTwo, i, exp2(a));
        write(naturalLogs, i, log(a));
        write(binaryLogs, i, log2(a));
        write(decimalLogs, i, log10(a));
        write(powers, i, pow(a, second[i]));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> exponentials;
    Uniform<OutputBuffer> powersOfTwo;
    Uniform<OutputBuffer> naturalLogs;
    Uniform<OutputBuffer> binaryLogs;
    Uniform<OutputBuffer> decimalLogs;
    Uniform<OutputBuffer> powers;
    EACP_SHADER(first,
                second,
                exponentials,
                powersOfTwo,
                naturalLogs,
                binaryLogs,
                decimalLogs,
                powers)
};

// A uniform has the name of a function the generated code calls.
struct ShapingKernel final : ComputeKernel
{
    ShapingKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = first[i];
        auto b = second[i];

        write(clamped, i, eacp::GPU::clamp(a, b, clamp));
        write(fractions, i, fract(a));
        write(signs, i, sign(a));
        write(steps, i, step(a, b));
        write(truncated, i, trunc(a));
        write(rounded, i, round(a));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> clamped;
    Uniform<OutputBuffer> fractions;
    Uniform<OutputBuffer> signs;
    Uniform<OutputBuffer> steps;
    Uniform<OutputBuffer> truncated;
    Uniform<OutputBuffer> rounded;
    Uniform<Float> clamp;
    EACP_SHADER(
        first, second, clamped, fractions, signs, steps, truncated, rounded, clamp)
};

// smoothed's edges are the same in every lane, and few of the lanes store to
// someLogs.
struct CompositeKernel final : ComputeKernel
{
    CompositeKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = first[i];
        auto b = second[i];

        write(roots, i, sqrt(a));
        write(inverseRoots, i, rsqrt(a));
        write(saturated, i, saturatingTanh(a));
        write(smoothed, i, smoothstep(sin(amount), exp(amount), a));
        write(fused, i, fma(a, b, amount));
        ifThen(a < b, [&] { write(someLogs, i, log(abs(a)) * cos(b)); });
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> roots;
    Uniform<OutputBuffer> inverseRoots;
    Uniform<OutputBuffer> saturated;
    Uniform<OutputBuffer> smoothed;
    Uniform<OutputBuffer> fused;
    Uniform<OutputBuffer> someLogs;
    Uniform<Float> amount;
    EACP_SHADER(first,
                second,
                roots,
                inverseRoots,
                saturated,
                smoothed,
                fused,
                someLogs,
                amount)
};

struct ConversionKernel final : ComputeKernel
{
    ConversionKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = first[i];
        auto bits = asUInt(second[i]);

        write(signeds, i, toInt(a));
        write(unsigneds, i, toUInt(a));
        write(fromSigned, i, toFloat(toInt(bits)));
        write(fromUnsigned, i, toFloat(bits));
        write(reinterpreted, i, asFloat(bits ^ 0x80000000u));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<IntOutputBuffer> signeds;
    Uniform<UIntOutputBuffer> unsigneds;
    Uniform<OutputBuffer> fromSigned;
    Uniform<OutputBuffer> fromUnsigned;
    Uniform<OutputBuffer> reinterpreted;
    EACP_SHADER(
        first, second, signeds, unsigneds, fromSigned, fromUnsigned, reinterpreted)
};

// Members named as the generated code's own variables, one past its longest
// name; an output read back between its stores; and uniform arithmetic.
struct NamingKernel final : ComputeKernel
{
    NamingKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto offset = threads * 2.0f + select;
        auto faded = mix(first[i],
                         second[i + 3u],
                         theAmountOfTheSecondInputInTheOutputOfThisKernel);

        write(theOutputThisKernelReadsBackBetweenItsTwoStores, i, faded + offset);
        write(theOutputThisKernelReadsBackBetweenItsTwoStores,
              i,
              theOutputThisKernelReadsBackBetweenItsTwoStores[i] * offset);
        write(thread,
              i,
              first[7u] + theOutputThisKernelReadsBackBetweenItsTwoStores[i]);
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> theOutputThisKernelReadsBackBetweenItsTwoStores;
    Uniform<OutputBuffer> thread;
    Uniform<Float> threads;
    Uniform<Float> select;
    Uniform<Float> theAmountOfTheSecondInputInTheOutputOfThisKernel;
    EACP_SHADER(first,
                second,
                theOutputThisKernelReadsBackBetweenItsTwoStores,
                thread,
                threads,
                select,
                theAmountOfTheSecondInputInTheOutputOfThisKernel)
};
} // namespace CpuComputeTests
