#pragma once

#include "LaneHelperKernels.h"

#include <concepts>
#include <type_traits>

namespace CpuComputeTests
{
template <typename Integer>
constexpr auto isSignedKernelInteger = std::same_as<Integer, Int>;

template <typename Integer>
using IntegerLiteral =
    std::conditional_t<isSignedKernelInteger<Integer>, int, unsigned>;

template <typename Integer>
using IntegerInput = std::
    conditional_t<isSignedKernelInteger<Integer>, IntInputBuffer, UIntInputBuffer>;

template <typename Integer>
using IntegerOutput = std::
    conditional_t<isSignedKernelInteger<Integer>, IntOutputBuffer, UIntOutputBuffer>;

// Component k is the integer that component(k), a Float, has the bits of.
template <typename Integer, int width, typename Component>
auto makeIntegerVector(const Component& component)
{
    auto integer = [&](unsigned k) { return makeIntegerOf<Integer>(component(k)); };

    if constexpr (isSignedKernelInteger<Integer>)
    {
        if constexpr (width == 2)
            return int2(integer(0u), integer(1u));
        else if constexpr (width == 3)
            return int3(integer(0u), integer(1u), integer(2u));
        else
            return int4(integer(0u), integer(1u), integer(2u), integer(3u));
    }
    else
    {
        if constexpr (width == 2)
            return uint2(integer(0u), integer(1u));
        else if constexpr (width == 3)
            return uint3(integer(0u), integer(1u), integer(2u));
        else
            return uint4(integer(0u), integer(1u), integer(2u), integer(3u));
    }
}

// As makeIntegerVector, or a float vector for a Float.
template <typename Scalar, int width, typename Component>
auto makeVectorOf(const Component& component)
{
    if constexpr (std::same_as<Scalar, Float>)
        return makeComponentwiseVector<width>(component);
    else
        return makeIntegerVector<Scalar, width>(component);
}

// Bit k is component k.
template <int width, typename Mask>
Int makeBitsOf(const Mask& mask)
{
    auto low = toInt(mask.x()) + toInt(mask.y()) * 2;

    if constexpr (width == 2)
        return low;
    else if constexpr (width == 3)
        return low + toInt(mask.z()) * 4;
    else
        return low + toInt(mask.z()) * 4 + toInt(mask.w()) * 8;
}

template <int width, typename Buffer>
auto readVector(const Buffer& buffer, const UInt& index)
{
    if constexpr (width == 2)
        return buffer.read2(index);
    else if constexpr (width == 3)
        return buffer.read3(index);
    else
        return buffer.read4(index);
}

// As ComponentwiseArithmeticKernel, on the integers of the inputs' bits.
template <typename Integer, int width>
struct IntegerVectorArithmeticKernel final : ComputeKernel
{
    using Literal = IntegerLiteral<Integer>;

    IntegerVectorArithmeticKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = makeIntegerVector<Integer, width>([&](unsigned k)
                                                   { return first[i + k]; });
        auto b = makeIntegerVector<Integer, width>([&](unsigned k)
                                                   { return second[i + k]; });
        auto scalar = makeIntegerOf<Integer>(second[i]);

        write(arithmetic, i, a * b + (scalar - a) * foldComponents - Literal {3});
        write(bitwise, i, (a & b) ^ (a | ~b) ^ (scalar & a));
        write(shifts,
              i,
              (a << b) ^ (a >> b) ^ (a >> scalar) ^ (Literal {5} << b)
                  ^ (a >> Literal {31}) ^ (b << Literal {35}) ^ (a << Literal {0}));
        write(bounded, i, min(a, b) * Literal {5} + max(a, b));

        if constexpr (isSignedKernelInteger<Integer>)
            write(others, i, -a * 3 + abs(b));
        else
            write(others,
                  i,
                  a / 7u + b % foldComponents * 3u + a / foldComponents + b % 16u);

        auto kept = var(a);
        ifThen(i % 3u == 0u, [&] { kept = kept.get() * b + foldComponents; });
        write(masked, i, kept.get().yx());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<IntegerOutput<Integer>> arithmetic;
    Uniform<IntegerOutput<Integer>> bitwise;
    Uniform<IntegerOutput<Integer>> shifts;
    Uniform<IntegerOutput<Integer>> bounded;
    Uniform<IntegerOutput<Integer>> others;
    Uniform<IntegerOutput<Integer>> masked;
    Uniform<Integer> foldComponents;
    EACP_SHADER(first,
                second,
                arithmetic,
                bitwise,
                shifts,
                bounded,
                others,
                masked,
                foldComponents)
};

// Every relation between two vectors of `Scalar`, and what Bool vectors do.
template <typename Scalar, int width>
struct VectorComparisonKernel final : ComputeKernel
{
    VectorComparisonKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeVectorOf<Scalar, width>([&](unsigned k) { return first[i + k]; });
        auto b =
            makeVectorOf<Scalar, width>([&](unsigned k) { return second[i + k]; });
        auto isLess = a < b;
        auto isEqual = a == b;

        write(relations,
              i,
              makeBitsOf<width>(isLess) + makeBitsOf<width>(a <= b) * 16
                  + makeBitsOf<width>(a > b) * 256 + makeBitsOf<width>(a >= b) * 4096
                  + makeBitsOf<width>(isEqual) * 65536
                  + makeBitsOf<width>(a != b) * 1048576);
        write(reductions,
              i,
              toInt(any(isLess)) + toInt(all(isLess)) * 2 + toInt(any(isEqual)) * 4
                  + toInt(all(!isEqual)) * 8 + toInt(any(any(isLess))) * 16
                  + toInt(all(bool2(isEqual.y(), true))) * 32);

        auto smaller = select(all(isLess), a, b);
        ifThen(any(isLess.yx()), [&] { write(chosen, i, smaller.x()); });

        auto kept = var(isLess);
        auto single = var(isLess.y());
        ifThen(i % 3u == 0u,
               [&]
               {
                   kept = !select(isEqual.x(), isEqual, kept.get());
                   single = select(single.get(), isEqual.x(), isLess.x());
               });
        write(masks, i, makeBitsOf<width>(kept.get()) + toInt(single.get()) * 16);
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<IntOutputBuffer> relations;
    Uniform<IntOutputBuffer> reductions;
    Uniform<IntOutputBuffer> masks;
    Uniform<std::conditional_t<std::same_as<Scalar, Float>,
                               OutputBuffer,
                               IntegerOutput<Scalar>>>
        chosen;
    EACP_SHADER(first, second, relations, reductions, masks, chosen)
};

template <int width>
struct VectorConversionKernel final : ComputeKernel
{
    VectorConversionKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });
        auto bits = asUInt(makeComponentwiseVector<width>(
            [&](unsigned k) { return second[i + k]; }));

        write(signeds, i, toInt(a));
        write(unsigneds, i, toUInt(a) ^ toUInt(toInt(bits) >> 3));
        write(fromSigned, i, toFloat(toInt(bits)));
        write(fromUnsigned, i, toFloat(bits));
        write(reinterpreted, i, asFloat(bits ^ 0x80000000u));

        auto kept = var(toInt(bits));
        ifThen(i % 3u == 0u, [&] { kept = toInt(a); });
        write(masked, i, select(i % 2u == 0u, kept.get(), toInt(bits)));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<IntOutputBuffer> signeds;
    Uniform<UIntOutputBuffer> unsigneds;
    Uniform<OutputBuffer> fromSigned;
    Uniform<OutputBuffer> fromUnsigned;
    Uniform<OutputBuffer> reinterpreted;
    Uniform<IntOutputBuffer> masked;
    EACP_SHADER(first,
                second,
                signeds,
                unsigneds,
                fromSigned,
                fromUnsigned,
                reinterpreted,
                masked)
};

template <typename Integer, int width>
struct VectorBitsKernel final : ComputeKernel
{
    using Literal = IntegerLiteral<Integer>;

    VectorBitsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = makeIntegerVector<Integer, width>([&](unsigned k)
                                                   { return first[i + k]; });
        auto b = makeIntegerVector<Integer, width>([&](unsigned k)
                                                   { return second[i + k]; });
        auto offset = asUInt(second[i]);
        auto count = asUInt(second[i + 1u]);

        write(counts,
              i,
              countOneBits(a) + countLeadingZeros(a) * Literal {64}
                  + countTrailingZeros(a) * Literal {4096});
        write(reversed, i, reverseBits(a));
        write(leadingBits, i, firstLeadingBit(a));
        write(trailingBits, i, firstTrailingBit(a));
        write(extracted, i, extractBits(a, offset, count) ^ extractBits(b, 3, 9));
        write(inserted, i, insertBits(a, b, offset, count));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<IntegerOutput<Integer>> counts;
    Uniform<IntegerOutput<Integer>> reversed;
    Uniform<IntegerOutput<Integer>> leadingBits;
    Uniform<IntegerOutput<Integer>> trailingBits;
    Uniform<IntegerOutput<Integer>> extracted;
    Uniform<IntegerOutput<Integer>> inserted;
    EACP_SHADER(first,
                second,
                counts,
                reversed,
                leadingBits,
                trailingBits,
                extracted,
                inserted)
};

// Vector reads of an integer buffer, past its end included, and vector stores
// under masks.
template <typename Integer, int width>
struct IntegerVectorMemoryKernel final : ComputeKernel
{
    IntegerVectorMemoryKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto anywhere = asUInt(second[i]);

        write(everyLane, i, readVector<width>(elements, i));

        auto kept = var(readVector<width>(elements, i + 1u));
        ifThen(i % 3u == 0u,
               [&]
               {
                   kept = readVector<width>(elements, anywhere);
                   write(someLanes, i, kept.get() + kept.get());
               });

        write(readBack, i, kept.get() ^ readVector<width>(everyLane, i));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<IntegerInput<Integer>> elements;
    Uniform<IntegerOutput<Integer>> everyLane;
    Uniform<IntegerOutput<Integer>> someLanes;
    Uniform<IntegerOutput<Integer>> readBack;
    EACP_SHADER(first, second, elements, everyLane, someLanes, readBack)
};

struct PackedBytesKernel final : ComputeKernel
{
    PackedBytesKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto element = [&](unsigned k)
        { return k < 2u ? first[i + k] : second[i + k]; };
        auto signeds = makeIntegerVector<Int, 4>(element);
        auto unsigneds = makeIntegerVector<UInt, 4>(element);

        write(signedBytes, i, packInt8x4(signeds));
        write(unsignedBytes, i, packUInt8x4(unsigneds));
        write(narrowed, i, packInt8x4(toInt(makeComponentwiseVector<4>(element))));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<UIntOutputBuffer> signedBytes;
    Uniform<UIntOutputBuffer> unsignedBytes;
    Uniform<UIntOutputBuffer> narrowed;
    EACP_SHADER(first, second, signedBytes, unsignedBytes, narrowed)
};
} // namespace CpuComputeTests
