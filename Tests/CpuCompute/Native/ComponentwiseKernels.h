#pragma once

#include <eacp/GPU/Codegen/ComputeKernel.h>

namespace CpuComputeTests
{
using namespace eacp::GPU;

// A float vector of `width` components, component k being component(k), or a Float
// for a width of one.
template <int width, typename Component>
auto makeComponentwiseVector(const Component& component)
{
    if constexpr (width == 1)
        return component(0u);
    else if constexpr (width == 2)
        return float2(component(0u), component(1u));
    else if constexpr (width == 3)
        return float3(component(0u), component(1u), component(2u));
    else
        return float4(component(0u), component(1u), component(2u), component(3u));
}

// Each thread's operands are consecutive elements starting at its own, and each
// output has `width` elements a thread.
template <int width>
struct ComponentwiseArithmeticKernel final : ComputeKernel
{
    ComponentwiseArithmeticKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });
        auto b = makeComponentwiseVector<width>([&](unsigned k)
                                                { return second[i + k]; });
        auto scalar = second[i];
        auto offsets = makeComponentwiseVector<width>(
                           [&](unsigned k) { return gain * ((float) k + 0.5f); })
                           * 2.0f
                       - 1.0f;

        write(sums, i, a + b);
        write(differences, i, scalar - a);
        write(products, i, a * b);
        write(quotients, i, a / scalar);
        write(negated, i, -b);
        write(combined, i, (1.0f / b - a * gain) * offsets + (scalar + b));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> sums;
    Uniform<OutputBuffer> differences;
    Uniform<OutputBuffer> products;
    Uniform<OutputBuffer> quotients;
    Uniform<OutputBuffer> negated;
    Uniform<OutputBuffer> combined;
    Uniform<Float> gain;
    EACP_SHADER(first,
                second,
                sums,
                differences,
                products,
                quotients,
                negated,
                combined,
                gain)
};

template <int width>
struct ComponentwiseMathKernel final : ComputeKernel
{
    ComponentwiseMathKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });
        auto b = makeComponentwiseVector<width>([&](unsigned k)
                                                { return second[i + k]; });
        auto scalar = second[i];

        write(bounded, i, min(a, b));
        write(greatest, i, max(a, scalar));
        write(rounded, i, floor(a) - ceil(b));
        write(mixed, i, mix(a, b, scalar));
        write(selected, i, select(first[i] < scalar, abs(a), b));

        auto kept = var(mix(-1.5f, b, a));
        ifThen(i % 3u == 0u, [&] { kept = kept.get() * applyEach + min(0.5f, a); });
        write(widened, i, kept.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> bounded;
    Uniform<OutputBuffer> greatest;
    Uniform<OutputBuffer> rounded;
    Uniform<OutputBuffer> mixed;
    Uniform<OutputBuffer> selected;
    Uniform<OutputBuffer> widened;
    Uniform<Float> applyEach;
    EACP_SHADER(first,
                second,
                bounded,
                greatest,
                rounded,
                mixed,
                selected,
                widened,
                applyEach)
};

template <int width>
struct ComponentwiseUnaryKernel final : ComputeKernel
{
    ComponentwiseUnaryKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });

        write(roots, i, sqrt(a));
        write(inverseRoots, i, rsqrt(a));
        write(truncated, i, trunc(a));
        write(rounded, i, round(a));
        write(fractions, i, fract(a));
        write(signs, i, sign(a));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> roots;
    Uniform<OutputBuffer> inverseRoots;
    Uniform<OutputBuffer> truncated;
    Uniform<OutputBuffer> rounded;
    Uniform<OutputBuffer> fractions;
    Uniform<OutputBuffer> signs;
    EACP_SHADER(
        first, second, roots, inverseRoots, truncated, rounded, fractions, signs)
};

template <int width>
struct ComponentwiseBoundsKernel final : ComputeKernel
{
    ComponentwiseBoundsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });
        auto b = makeComponentwiseVector<width>([&](unsigned k)
                                                { return second[i + k]; });
        auto c =
            makeComponentwiseVector<width>([&](unsigned k) { return third[i + k]; });
        auto scalar = second[i];

        write(clamped, i, clamp(a, b, c));
        write(clampedToScalars, i, clamp(a, scalar, 0.75f));
        write(clampedLiteral, i, clamp(0.5f, b, scalar));
        write(stepped, i, step(b, a));
        write(steppedAtScalars, i, step(scalar, a) + 2.0f * step(b, 0.5f));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<InputBuffer> third;
    Uniform<OutputBuffer> clamped;
    Uniform<OutputBuffer> clampedToScalars;
    Uniform<OutputBuffer> clampedLiteral;
    Uniform<OutputBuffer> stepped;
    Uniform<OutputBuffer> steppedAtScalars;
    EACP_SHADER(first,
                second,
                third,
                clamped,
                clampedToScalars,
                clampedLiteral,
                stepped,
                steppedAtScalars)
};

template <int width>
struct ComponentwiseBlendKernel final : ComputeKernel
{
    ComponentwiseBlendKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });
        auto b = makeComponentwiseVector<width>([&](unsigned k)
                                                { return second[i + k]; });
        auto c =
            makeComponentwiseVector<width>([&](unsigned k) { return third[i + k]; });
        auto scalar = second[i];

        write(smoothed, i, smoothstep(b, c, a));
        write(smoothedAtOneEdge, i, smoothstep(scalar, scalar, a));
        write(smoothedLiteral, i, smoothstep(0.0f, 1.0f, a));
        write(fused, i, fma(a, b, c));
        write(roundingErrors, i, fma(a, scalar, -(a * scalar)));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<InputBuffer> third;
    Uniform<OutputBuffer> smoothed;
    Uniform<OutputBuffer> smoothedAtOneEdge;
    Uniform<OutputBuffer> smoothedLiteral;
    Uniform<OutputBuffer> fused;
    Uniform<OutputBuffer> roundingErrors;
    EACP_SHADER(first,
                second,
                third,
                smoothed,
                smoothedAtOneEdge,
                smoothedLiteral,
                fused,
                roundingErrors)
};

// The kernels below make their calls inside a branch where `inBranch`, two threads
// in three taking it.
template <int width, bool inBranch = false>
struct ComponentwiseCircularKernel final : ComputeKernel
{
    ComponentwiseCircularKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });

        auto writeAll = [&]
        {
            write(sines, i, sin(a));
            write(cosines, i, cos(a));
            write(tangents, i, tan(a));
            write(arcSines, i, asin(a));
            write(arcCosines, i, acos(a));
            write(arcTangents, i, atan(a));
        };

        if constexpr (inBranch)
            ifThen(i % 3u != 1u, writeAll);
        else
            writeAll();
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> sines;
    Uniform<OutputBuffer> cosines;
    Uniform<OutputBuffer> tangents;
    Uniform<OutputBuffer> arcSines;
    Uniform<OutputBuffer> arcCosines;
    Uniform<OutputBuffer> arcTangents;
    EACP_SHADER(
        first, second, sines, cosines, tangents, arcSines, arcCosines, arcTangents)
};

template <int width, bool inBranch = false>
struct ComponentwiseHyperbolicKernel final : ComputeKernel
{
    ComponentwiseHyperbolicKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });

        auto writeAll = [&]
        {
            write(sines, i, sinh(a));
            write(cosines, i, cosh(a));
            write(tangents, i, tanh(a));
            write(areaSines, i, asinh(a));
            write(areaCosines, i, acosh(a));
            write(areaTangents, i, atanh(a));
        };

        if constexpr (inBranch)
            ifThen(i % 3u != 1u, writeAll);
        else
            writeAll();
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> sines;
    Uniform<OutputBuffer> cosines;
    Uniform<OutputBuffer> tangents;
    Uniform<OutputBuffer> areaSines;
    Uniform<OutputBuffer> areaCosines;
    Uniform<OutputBuffer> areaTangents;
    EACP_SHADER(first,
                second,
                sines,
                cosines,
                tangents,
                areaSines,
                areaCosines,
                areaTangents)
};

template <int width, bool inBranch = false>
struct ComponentwiseExponentialKernel final : ComputeKernel
{
    ComponentwiseExponentialKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });

        auto writeAll = [&]
        {
            write(exponentials, i, exp(a));
            write(powersOfTwo, i, exp2(a));
            write(logarithms, i, log(a));
            write(binaryLogarithms, i, log2(a));
            write(decimalLogarithms, i, log10(a));
            write(saturated, i, saturatingTanh(a));
        };

        if constexpr (inBranch)
            ifThen(i % 3u != 1u, writeAll);
        else
            writeAll();
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> exponentials;
    Uniform<OutputBuffer> powersOfTwo;
    Uniform<OutputBuffer> logarithms;
    Uniform<OutputBuffer> binaryLogarithms;
    Uniform<OutputBuffer> decimalLogarithms;
    Uniform<OutputBuffer> saturated;
    EACP_SHADER(first,
                second,
                exponentials,
                powersOfTwo,
                logarithms,
                binaryLogarithms,
                decimalLogarithms,
                saturated)
};

template <int width, bool inBranch = false>
struct ComponentwisePowerKernel final : ComputeKernel
{
    ComponentwisePowerKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });
        auto b = makeComponentwiseVector<width>([&](unsigned k)
                                                { return second[i + k]; });
        auto scalar = second[i];

        auto writeAll = [&]
        {
            write(powers, i, pow(a, b));
            write(scalarPowers, i, pow(a, scalar));
            write(literalPowers, i, pow(-2.0f, b));
            write(angles, i, atan2(a, b));
            write(scalarAngles, i, atan2(a, scalar));
        };

        if constexpr (inBranch)
            ifThen(i % 3u != 1u, writeAll);
        else
            writeAll();

        auto kept = var(a);
        ifThen(i % 3u == 0u,
               [&] { kept = sin(kept.get()) + asinh(b) + pow(a, 0.5f); });
        write(maskedSums, i, kept.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> powers;
    Uniform<OutputBuffer> scalarPowers;
    Uniform<OutputBuffer> literalPowers;
    Uniform<OutputBuffer> angles;
    Uniform<OutputBuffer> scalarAngles;
    Uniform<OutputBuffer> maskedSums;
    EACP_SHADER(first,
                second,
                powers,
                scalarPowers,
                literalPowers,
                angles,
                scalarAngles,
                maskedSums)
};
} // namespace CpuComputeTests
