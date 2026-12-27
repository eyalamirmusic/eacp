#pragma once

#include "IntegerVectorKernels.h"

#include <bit>
#include <cstdint>

namespace CpuComputeTests
{
template <typename Integer, int width, typename Component>
auto makeIntegerValue(const Component& component)
{
    if constexpr (width == 1)
        return makeIntegerOf<Integer>(component(0u));
    else
        return makeIntegerVector<Integer, width>(component);
}

template <typename Integer, int width>
struct IntegerDivisionKernel final : ComputeKernel
{
    using Literal = IntegerLiteral<Integer>;

    static constexpr auto zero = Literal {0};
    static constexpr auto one = Literal {1};
    static constexpr auto seven = Literal {7};
    static constexpr auto everyBit = std::bit_cast<Literal>(0xffffffffu);
    static constexpr auto minusThree = std::bit_cast<Literal>(0xfffffffdu);
    static constexpr auto highestBit = std::bit_cast<Literal>(0x80000000u);

    IntegerDivisionKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = makeIntegerValue<Integer, width>([&](unsigned k)
                                                  { return first[i + k]; });
        auto b = makeIntegerValue<Integer, width>([&](unsigned k)
                                                  { return second[i + k]; });
        auto scalar = makeIntegerOf<Integer>(second[i]);

        write(quotients, i, a / b);
        write(remainders, i, a % b);
        write(mixed,
              i,
              (a / scalar) ^ (scalar % a) ^ (a % scalar) ^ (scalar / b) ^ (seven / b)
                  ^ (minusThree % b) ^ (divisor / b));
        write(byUniform, i, (a / divisor) ^ (b % divisor));
        write(byConstants,
              i,
              (a / zero) ^ (a % zero) ^ (a / one) ^ (b % one) ^ (a / seven)
                  ^ (b % seven) ^ (a / everyBit) ^ (b % everyBit) ^ (a / minusThree)
                  ^ (b % minusThree) ^ (a / highestBit) ^ (b % highestBit)
                  ^ (a % Literal {16}));

        auto kept = var(a);
        ifThen(scalar != zero,
               [&]
               {
                   kept = (kept.get() / scalar) ^ (b % divisor);
                   ifThen(scalar > seven, [&] { kept = kept.get() % scalar; });
               });
        write(guarded, i, kept.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<IntegerOutput<Integer>> quotients;
    Uniform<IntegerOutput<Integer>> remainders;
    Uniform<IntegerOutput<Integer>> mixed;
    Uniform<IntegerOutput<Integer>> byUniform;
    Uniform<IntegerOutput<Integer>> byConstants;
    Uniform<IntegerOutput<Integer>> guarded;
    Uniform<Integer> divisor;
    EACP_SHADER(first,
                second,
                quotients,
                remainders,
                mixed,
                byUniform,
                byConstants,
                guarded,
                divisor)
};

// Divides signed and unsigned values by constants and uniforms of the same bits.
struct MixedSignDivisionKernel final : ComputeKernel
{
    MixedSignDivisionKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = asUInt(first[i]);
        auto p = toInt(a);

        write(unsigneds, i, (a / 3u) ^ (a % divisor));
        write(signeds, i, (p / 3) ^ (p % signedDivisor));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<UIntOutputBuffer> unsigneds;
    Uniform<IntOutputBuffer> signeds;
    Uniform<UInt> divisor;
    Uniform<Int> signedDivisor;
    EACP_SHADER(first, second, unsigneds, signeds, divisor, signedDivisor)
};

struct BoolEqualityKernel final : ComputeKernel
{
    BoolEqualityKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = first[i];
        auto b = second[i];
        auto isLess = a < b;
        auto isNegative = toInt(asUInt(b)) < 0;
        auto isEven = i % 2u == 0u;

        auto areAlike = isLess == isNegative;
        auto areUnlike = isLess != isNegative;
        write(relations,
              i,
              toInt(areAlike) + toInt(areUnlike) * 2 + toInt(areAlike != isEven) * 4
                  + toInt(areUnlike == isEven) * 8 + toInt(isLess == isLess) * 16
                  + toInt((!isLess) != isLess) * 32
                  + toInt(isLess == !(a >= b)) * 64);

        auto kept = var(isLess);
        ifThen(isNegative != isEven,
               [&]
               {
                   kept = kept.get() == isNegative;
                   write(someLanes, i, select(kept.get() != isEven, a, b));
               });
        write(masks, i, toInt(kept.get()));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<IntOutputBuffer> relations;
    Uniform<IntOutputBuffer> masks;
    Uniform<OutputBuffer> someLanes;
    EACP_SHADER(first, second, relations, masks, someLanes)
};
} // namespace CpuComputeTests
