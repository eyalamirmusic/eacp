#pragma once

#include "IntegerVectorKernels.h"

namespace CpuComputeTests
{
// Uniforms of every width between scalars, so that each starts at a word of its
// own.
struct UniformLayoutKernel final : ComputeKernel
{
    UniformLayoutKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = float3(first[i], second[i], second[i + 1u]);

        write(triples, i, a * scale + offset * gain - bias);
        write(quads, i, float4(pair, offset.y(), scale) * second[i] - quad);

        auto signedBits = makeIntegerOf<Int>(second[i]);
        write(signeds,
              i,
              int4(signedPair * signedBits, signedOne, signedTriple.z())
                  ^ signedQuad);

        auto unsignedBits = asUInt(second[i]);
        auto kept = var(unsignedTriple);
        ifThen(i % 3u == 1u,
               [&] { kept = (unsignedTriple + unsignedBits) << unsignedOne; });
        write(unsigneds,
              i,
              uint4(kept.get(), unsignedPair.y() - unsignedPair.x()) | unsignedQuad);
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> triples;
    Uniform<OutputBuffer> quads;
    Uniform<IntOutputBuffer> signeds;
    Uniform<UIntOutputBuffer> unsigneds;
    Uniform<Float> gain;
    Uniform<Float3> offset;
    Uniform<Float> bias;
    Uniform<Float2> pair;
    Uniform<Int> signedOne;
    Uniform<Int2> signedPair;
    Uniform<Float4> quad;
    Uniform<UInt> unsignedOne;
    Uniform<UInt3> unsignedTriple;
    Uniform<Float> scale;
    Uniform<Int4> signedQuad;
    Uniform<UInt2> unsignedPair;
    Uniform<Int3> signedTriple;
    Uniform<UInt4> unsignedQuad;
    EACP_SHADER(first,
                second,
                triples,
                quads,
                signeds,
                unsigneds,
                gain,
                offset,
                bias,
                pair,
                signedOne,
                signedPair,
                quad,
                unsignedOne,
                unsignedTriple,
                scale,
                signedQuad,
                unsignedPair,
                signedTriple,
                unsignedQuad)
};

template <int columns, int rows, typename... Columns>
MatrixOf<columns, rows> joinColumns(const Columns&... column)
{
    constexpr auto shape = columns * 10 + rows;

    if constexpr (shape == 22)
        return float2x2(column...);
    else if constexpr (shape == 23)
        return float2x3(column...);
    else if constexpr (shape == 24)
        return float2x4(column...);
    else if constexpr (shape == 32)
        return float3x2(column...);
    else if constexpr (shape == 33)
        return float3x3(column...);
    else if constexpr (shape == 34)
        return float3x4(column...);
    else if constexpr (shape == 42)
        return float4x2(column...);
    else if constexpr (shape == 43)
        return float4x3(column...);
    else
        return float4x4(column...);
}

// Element (column, row) is element(column * rows + row).
template <int columns, int rows, typename Element>
MatrixOf<columns, rows> makeMatrix(const Element& element)
{
    auto column = [&](unsigned which)
    {
        return makeComponentwiseVector<rows>(
            [&](unsigned row) { return element(which * (unsigned) rows + row); });
    };

    if constexpr (columns == 2)
        return joinColumns<columns, rows>(column(0u), column(1u));
    else if constexpr (columns == 3)
        return joinColumns<columns, rows>(column(0u), column(1u), column(2u));
    else
        return joinColumns<columns, rows>(
            column(0u), column(1u), column(2u), column(3u));
}

// Finite, of either sign and of two magnitudes far apart, so that a sum of a few
// depends on their order.
inline Float makeCancellingValue(const UInt& index, unsigned which)
{
    auto small = toFloat((index * 37u + which * 101u) % 257u) - 128.4f;
    return which % 3u == 1u ? small : small * 3.0e6f;
}

struct MatrixKernel : ComputeKernel
{
    template <typename Matrix>
    void
        writeColumns(const OutputBuffer& output, const UInt& i, const Matrix& matrix)
    {
        constexpr auto columns = (unsigned) Matrix::columns;

        for (auto column = 0u; column < columns; ++column)
            write(output, i * columns + column, matrix[(int) column]);
    }
};

template <int columns, int rows>
struct MatrixProductKernel final : MatrixKernel
{
    static constexpr auto otherColumns = columns % 3 + 2;

    MatrixProductKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto cancelling = [&](unsigned k) { return makeCancellingValue(i, k); };
        auto interesting = [&](unsigned k) { return second[i + k]; };
        auto matrix = makeMatrix<columns, rows>(cancelling);
        auto other = makeMatrix<otherColumns, columns>(cancelling);
        auto extremes = makeMatrix<rows, columns>(interesting);

        write(transformed,
              i,
              transform * makeComponentwiseVector<columns>(cancelling));
        write(projected, i, makeComponentwiseVector<rows>(cancelling) * matrix);
        writeColumns(products, i, matrix * other);
        writeColumns(squares, i, matrix * transpose(transform));
        writeColumns(extremeProducts, i, extremes * transform);
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> transformed;
    Uniform<OutputBuffer> projected;
    Uniform<OutputBuffer> products;
    Uniform<OutputBuffer> squares;
    Uniform<OutputBuffer> extremeProducts;
    Uniform<Float> gain;
    Uniform<MatrixOf<columns, rows>> transform;
    EACP_SHADER(first,
                second,
                transformed,
                projected,
                products,
                squares,
                extremeProducts,
                gain,
                transform)
};

template <int columns, int rows>
struct MatrixValueKernel final : MatrixKernel
{
    MatrixValueKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a =
            makeMatrix<columns, rows>([&](unsigned k) { return second[i + k]; });
        auto b = makeMatrix<columns, rows>([&](unsigned k)
                                           { return makeCancellingValue(i, k); });

        writeColumns(sums, i, a * gain + transform - b);
        writeColumns(scaled, i, 3.0f * b / second[i] + gain * transform);
        writeColumns(transposed, i, transpose(a));

        auto anywhere = second[i];
        write(picked, i * 4u, a[makeIntegerOf<Int>(anywhere)]);
        write(picked, i * 4u + 1u, transform[makeIntegerOf<UInt>(anywhere)]);
        write(picked, i * 4u + 2u, a[1] * transform[columns - 1].y());
        write(picked, i * 4u + 3u, b[toInt(i % 7u) - 1]);

        auto kept = var(a);
        ifThen(
            i % 3u == 0u,
            [&]
            {
                kept = transform;
                ifThen(second[i] > gain, [&] { kept = kept.get() + b; });
            },
            [&] { ifThen(i % 5u == 0u, [&] { kept = b; }); });
        writeColumns(assigned, i, kept.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> sums;
    Uniform<OutputBuffer> scaled;
    Uniform<OutputBuffer> transposed;
    Uniform<OutputBuffer> picked;
    Uniform<OutputBuffer> assigned;
    Uniform<Float> gain;
    Uniform<MatrixOf<columns, rows>> transform;
    EACP_SHADER(
        first, second, sums, scaled, transposed, picked, assigned, gain, transform)
};

template <int order>
struct DeterminantKernel final : ComputeKernel
{
    DeterminantKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto matrix = makeMatrix<order, order>(
            [&](unsigned k) { return makeCancellingValue(i, k * k + k); });

        write(cancelling, i, determinant(matrix));
        write(extreme,
              i,
              determinant(makeMatrix<order, order>([&](unsigned k)
                                                   { return second[i + k]; })));
        write(uniformScaled, i, determinant(transform) * second[i]);
        write(composed, i, determinant(transpose(matrix) * transform) + gain);
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> cancelling;
    Uniform<OutputBuffer> extreme;
    Uniform<OutputBuffer> uniformScaled;
    Uniform<OutputBuffer> composed;
    Uniform<Float> gain;
    Uniform<MatrixOf<order, order>> transform;
    EACP_SHADER(
        first, second, cancelling, extreme, uniformScaled, composed, gain, transform)
};
} // namespace CpuComputeTests
