#pragma once

#include "ComponentwiseKernels.h"

#include <concepts>

namespace CpuComputeTests
{
template <int width>
struct ComponentwiseHelperKernel final : ComputeKernel
{
    ComponentwiseHelperKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeComponentwiseVector<width>([&](unsigned k) { return first[i + k]; });
        auto b = makeComponentwiseVector<width>([&](unsigned k)
                                                { return second[i + k]; });

        write(errors, i, erf(a));
        write(complementaryErrors, i, erfc(a));
        write(quantized, i, quantizeToF16(a));

        auto kept = var(b);
        ifThen(i % 3u == 0u, [&] { kept = quantizeToF16(kept.get()) + erf(a); });
        write(masked, i, kept.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> errors;
    Uniform<OutputBuffer> complementaryErrors;
    Uniform<OutputBuffer> quantized;
    Uniform<OutputBuffer> masked;
    EACP_SHADER(first, second, errors, complementaryErrors, quantized, masked)
};

template <typename Integer>
Integer makeIntegerOf(const Float& bits)
{
    if constexpr (std::same_as<Integer, Int>)
        return toInt(asUInt(bits));
    else
        return asUInt(bits);
}

inline UInt makeUnsignedOf(const UInt& value)
{
    return value;
}

inline UInt makeUnsignedOf(const Int& value)
{
    return toUInt(value);
}

template <typename Integer>
struct BitCountKernel final : ComputeKernel
{
    BitCountKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto value = makeIntegerOf<Integer>(first[i]);

        write(ones, i, makeUnsignedOf(countOneBits(value)));
        write(reversed, i, makeUnsignedOf(reverseBits(value)));
        write(leadingZeros, i, makeUnsignedOf(countLeadingZeros(value)));
        write(trailingZeros, i, makeUnsignedOf(countTrailingZeros(value)));
        write(leadingBits, i, makeUnsignedOf(firstLeadingBit(value)));
        write(trailingBits, i, makeUnsignedOf(firstTrailingBit(value)));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<UIntOutputBuffer> ones;
    Uniform<UIntOutputBuffer> reversed;
    Uniform<UIntOutputBuffer> leadingZeros;
    Uniform<UIntOutputBuffer> trailingZeros;
    Uniform<UIntOutputBuffer> leadingBits;
    Uniform<UIntOutputBuffer> trailingBits;
    EACP_SHADER(first,
                second,
                ones,
                reversed,
                leadingZeros,
                trailingZeros,
                leadingBits,
                trailingBits)
};

template <typename Integer>
struct BitFieldKernel final : ComputeKernel
{
    BitFieldKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto value = makeIntegerOf<Integer>(first[i]);
        auto newBits = makeIntegerOf<Integer>(third[i + 1u]);
        auto offset = asUInt(second[i]);
        auto count = asUInt(third[i]);

        write(extracted, i, makeUnsignedOf(extractBits(value, offset, count)));
        write(
            inserted, i, makeUnsignedOf(insertBits(value, newBits, offset, count)));
        write(literals,
              i,
              makeUnsignedOf(extractBits(value, 0, 32))
                  + makeUnsignedOf(extractBits(value, 5, bitFieldOf)) * 3u
                  + makeUnsignedOf(insertBits(value, newBits, 0, 32)) * 5u
                  + makeUnsignedOf(insertBits(value, newBits, 32, 4)) * 7u);

        auto kept = var(value);
        ifThen(i % 3u == 0u, [&] { kept = extractBits(kept.get(), offset, count); });
        write(masked, i, makeUnsignedOf(kept.get()));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<InputBuffer> third;
    Uniform<UIntOutputBuffer> extracted;
    Uniform<UIntOutputBuffer> inserted;
    Uniform<UIntOutputBuffer> literals;
    Uniform<UIntOutputBuffer> masked;
    Uniform<UInt> bitFieldOf;
    EACP_SHADER(
        first, second, third, extracted, inserted, literals, masked, bitFieldOf)
};

struct PackedValueKernel final : ComputeKernel
{
    PackedValueKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = first[i];
        auto b = second[i];
        auto pair = float2(a, b);
        auto quad = float4(a, b, first[i + 1u], second[i + 2u]);

        write(halves, i, packHalf2(pair));
        write(bfloats, i, packBFloat16x2(pair));
        write(unormPairs, i, packUnorm16x2(pair));
        write(snormPairs, i, packSnorm16x2(pair));
        write(unormQuads, i, packUnorm8x4(quad));
        write(snormQuads, i, packSnorm8x4(quad));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<UIntOutputBuffer> halves;
    Uniform<UIntOutputBuffer> bfloats;
    Uniform<UIntOutputBuffer> unormPairs;
    Uniform<UIntOutputBuffer> snormPairs;
    Uniform<UIntOutputBuffer> unormQuads;
    Uniform<UIntOutputBuffer> snormQuads;
    EACP_SHADER(first,
                second,
                halves,
                bfloats,
                unormPairs,
                snormPairs,
                unormQuads,
                snormQuads)
};

struct UnpackPairsKernel final : ComputeKernel
{
    UnpackPairsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto bits = asUInt(first[i]);

        write(halves, i, unpackHalf2(bits));
        write(bfloats, i, unpackBFloat16x2(bits));
        write(unorms, i, unpackUnorm16x2(bits));
        write(snorms, i, unpackSnorm16x2(bits));

        auto kept = var(unpackHalf2(unpackEachLane));
        ifThen(i % 3u == 0u,
               [&] { kept = unpackHalf2(packHalf2(kept.get()) ^ bits); });
        write(masked, i, kept.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> halves;
    Uniform<OutputBuffer> bfloats;
    Uniform<OutputBuffer> unorms;
    Uniform<OutputBuffer> snorms;
    Uniform<OutputBuffer> masked;
    Uniform<UInt> unpackEachLane;
    EACP_SHADER(
        first, second, halves, bfloats, unorms, snorms, masked, unpackEachLane)
};

struct UnpackQuadsKernel final : ComputeKernel
{
    UnpackQuadsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto bits = asUInt(first[i]);
        auto eight = unpackInt4x8(bits);
        auto unsignedEight = unpackUInt4x8(bits);

        write(bytes, i, unpackInt8x4(bits));
        write(unsignedBytes, i, unpackUInt8x4(bits));
        write(nibbles, i, eight.low + eight.high * 100.0f);
        write(unsignedNibbles, i, unsignedEight.low + unsignedEight.high * 100.0f);
        write(unorms, i, unpackUnorm8x4(bits));
        write(snorms, i, unpackSnorm8x4(bits));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> bytes;
    Uniform<OutputBuffer> unsignedBytes;
    Uniform<OutputBuffer> nibbles;
    Uniform<OutputBuffer> unsignedNibbles;
    Uniform<OutputBuffer> unorms;
    Uniform<OutputBuffer> snorms;
    EACP_SHADER(first,
                second,
                bytes,
                unsignedBytes,
                nibbles,
                unsignedNibbles,
                unorms,
                snorms)
};

// The last threads read past the end of first, and so does a third of them at any
// index.
struct NarrowReadKernel final : ComputeKernel
{
    NarrowReadKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto anywhere = asUInt(second[i]);

        write(halves, i, first.readHalf(i * 3u));
        write(bfloats, i, first.readBFloat16(i * 3u) + first.readBFloat16(9u));
        write(bytes, i, first.readInt8(i * 5u));
        write(unsignedBytes, i, first.readUInt8(i * 5u) + first.readUInt8(6u));

        auto single = var(first[i]);
        auto quad = var(first.readUInt8x4(i));

        ifThen(i % 3u == 0u,
               [&]
               {
                   single = first.readHalf(anywhere) + first.readInt8(anywhere)
                            + first.readBFloat16(i * 7u);
                   quad = first.readHalf4(anywhere) + first.readInt8x4(anywhere);
               });

        write(maskedReads, i, single.get());
        write(maskedQuads, i, quad.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> halves;
    Uniform<OutputBuffer> bfloats;
    Uniform<OutputBuffer> bytes;
    Uniform<OutputBuffer> unsignedBytes;
    Uniform<OutputBuffer> maskedReads;
    Uniform<OutputBuffer> maskedQuads;
    EACP_SHADER(first,
                second,
                halves,
                bfloats,
                bytes,
                unsignedBytes,
                maskedReads,
                maskedQuads)
};
} // namespace CpuComputeTests
