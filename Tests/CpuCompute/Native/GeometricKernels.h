#pragma once

#include "ComponentwiseKernels.h"

namespace CpuComputeTests
{
// Operands and outputs are laid out as those of ComponentwiseArithmeticKernel;
// the scalar outputs have one element a thread.
template <int width>
struct GeometricMeasureKernel final : ComputeKernel
{
    GeometricMeasureKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });
        auto b = makeComponentwiseVector<width>([&](unsigned k)
                                                { return second[i + k]; });

        write(dots, i, dot(a, b));
        write(lengths, i, length(b));
        write(distances, i, distance(a, b));
        write(directions, i, normalize(b));
        write(equalDirections, i, normalize(a));

        auto kept = var(normalize(a - b));
        ifThen(i % 3u == 0u,
               [&] { kept = kept.get() * dot(a, b) + normalize(b) * dotProduct; });
        write(maskedDirections, i, kept.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> dots;
    Uniform<OutputBuffer> lengths;
    Uniform<OutputBuffer> distances;
    Uniform<OutputBuffer> directions;
    Uniform<OutputBuffer> equalDirections;
    Uniform<OutputBuffer> maskedDirections;
    Uniform<Float> dotProduct;
    EACP_SHADER(first,
                second,
                dots,
                lengths,
                distances,
                directions,
                equalDirections,
                maskedDirections,
                dotProduct)
};

template <int width>
struct GeometricTurnKernel final : ComputeKernel
{
    GeometricTurnKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });
        auto b = makeComponentwiseVector<width>([&](unsigned k)
                                                { return second[i + k]; });
        auto c =
            makeComponentwiseVector<width>([&](unsigned k) { return third[i + k]; });

        write(reflected, i, reflect(a, b));
        write(refracted, i, refract(a, b, third[i]));
        write(refractedLiteral, i, refract(b, a, 1.5f));
        write(facing, i, faceforward(a, b, c));

        auto kept = var(b);
        ifThen(i % 3u == 0u,
               [&] { kept = reflect(kept.get(), faceforward(c, a, b)); });
        write(maskedTurns, i, kept.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<InputBuffer> third;
    Uniform<OutputBuffer> reflected;
    Uniform<OutputBuffer> refracted;
    Uniform<OutputBuffer> refractedLiteral;
    Uniform<OutputBuffer> facing;
    Uniform<OutputBuffer> maskedTurns;
    EACP_SHADER(first,
                second,
                third,
                reflected,
                refracted,
                refractedLiteral,
                facing,
                maskedTurns)
};

struct GeometricCrossKernel final : ComputeKernel
{
    GeometricCrossKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<3>([&](unsigned k) { return first[i + k]; });
        auto b =
            makeComponentwiseVector<3>([&](unsigned k) { return second[i + k]; });

        write(crossed, i, cross(a, b));
        write(crossedTwice, i, cross(cross(a, b), b));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> crossed;
    Uniform<OutputBuffer> crossedTwice;
    EACP_SHADER(first, second, crossed, crossedTwice)
};
} // namespace CpuComputeTests
