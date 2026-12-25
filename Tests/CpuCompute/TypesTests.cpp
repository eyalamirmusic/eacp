#include "Common.h"
#include "CountingHeap.h"

#include <NanoTest/NanoTest.h>

#include <eacp/GPU/CpuCompute/CpuCompute.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>

// The types of WGSL's stage 9, part A, on the CPU executor: every non-square
// float matrix shape - built from columns, read a column at a time at a fixed
// and a clamped dynamic index, transposed, multiplied by a vector on either
// side, by a matrix of every agreeing shape, scaled, summed and differenced -
// against a C++ reference over the same column-major floats, exactly; private
// arrays whose lanes each read and write their own elements (an insertion
// sort, a histogram binned through clamped indices, an array of matrices);
// the i32 storage buffers with their record reads and writes; and the
// realtime contract.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CpuCompute;

namespace TypesTests
{
namespace
{
constexpr auto threadCount = 70;
constexpr auto sentinel = -1234.5f;

const auto batchings = std::array {PlanOptions {}, PlanOptions {1}};

template <int Width>
FloatVectorOf<Width> readVector(const InputBuffer& values, const UInt& first)
{
    auto at = [&](unsigned offset) { return values[first + offset]; };

    if constexpr (Width == 2)
        return float2(at(0u), at(1u));
    else if constexpr (Width == 3)
        return float3(at(0u), at(1u), at(2u));
    else
        return float4(at(0u), at(1u), at(2u), at(3u));
}

template <int Columns, int Rows>
MatrixOf<Columns, Rows> readMatrix(const InputBuffer& values, const UInt& first)
{
    auto column = [&](int which)
    { return readVector<Rows>(values, first + (unsigned) (which * Rows)); };

    if constexpr (Columns == 2 && Rows == 2)
        return float2x2(column(0), column(1));
    else if constexpr (Columns == 2 && Rows == 3)
        return float2x3(column(0), column(1));
    else if constexpr (Columns == 2 && Rows == 4)
        return float2x4(column(0), column(1));
    else if constexpr (Columns == 3 && Rows == 2)
        return float3x2(column(0), column(1), column(2));
    else if constexpr (Columns == 3 && Rows == 3)
        return float3x3(column(0), column(1), column(2));
    else if constexpr (Columns == 3 && Rows == 4)
        return float3x4(column(0), column(1), column(2));
    else if constexpr (Columns == 4 && Rows == 2)
        return float4x2(column(0), column(1), column(2), column(3));
    else if constexpr (Columns == 4 && Rows == 3)
        return float4x3(column(0), column(1), column(2), column(3));
    else
        return float4x4(column(0), column(1), column(2), column(3));
}

// What a kernel writes one thread's results with: each component in order,
// through the kernel's own store.
template <typename Store>
struct Emitter
{
    void put(const Float& value)
    {
        store(base + (unsigned) offset, value);
        ++offset;
    }

    void put(const Float2& value)
    {
        put(value.x());
        put(value.y());
    }

    void put(const Float3& value)
    {
        put(value.x());
        put(value.y());
        put(value.z());
    }

    void put(const Float4& value)
    {
        put(value.x());
        put(value.y());
        put(value.z());
        put(value.w());
    }

    template <ShaderMatrixLike M>
    void put(const M& matrix)
    {
        for (auto column = 0; column < M::columns; ++column)
            put(matrix[column]);
    }

    Store store;
    UInt base;
    int offset = 0;
};

// Per thread: A and B (C x R), S (C x C), v (C), w (R) in, every operation of
// the shape out, in the order Reference below lays it down.
template <int Columns, int Rows>
struct ShapeKernel final : ComputeKernel
{
    static constexpr int inputStride =
        2 * Columns * Rows + Columns * Columns + Columns + Rows;
    static constexpr int outputStride = Rows + Columns + 6 * Columns * Rows
                                        + Rows * Rows + Columns * Columns
                                        + Columns * Rows + 2 * Rows + Columns * Rows;

    ShapeKernel() { compile(); }

    void define() override
    {
        auto id = threadId();
        auto first = id * (unsigned) inputStride;
        auto cr = (unsigned) (Columns * Rows);

        auto a = readMatrix<Columns, Rows>(values, first);
        auto b = readMatrix<Columns, Rows>(values, first + cr);
        auto s = readMatrix<Columns, Columns>(values, first + 2u * cr);
        auto v = readVector<Columns>(
            values, first + 2u * cr + (unsigned) (Columns * Columns));
        auto w = readVector<Rows>(
            values, first + 2u * cr + (unsigned) (Columns * Columns + Columns));

        auto store = [&](const UInt& at, const Float& value)
        { write(output, at, value); };
        auto out = Emitter<decltype(store)> {store, id * (unsigned) outputStride};
        out.put(a * v);
        out.put(w * a);
        out.put(a + b);
        out.put(a - b);
        out.put(2.f * a);
        out.put(a * 0.5f);
        out.put(a / 4.f);
        out.put(transpose(a));
        out.put(a * transpose(b));
        out.put(transpose(a) * b);
        out.put(a * s);
        out.put(a[toInt(id % 7u) - 2]);
        out.put(a[id % 5u]);

        auto pair = privateArray(a, b);
        out.put(pair[id % 2u]);
    }

    Uniform<InputBuffer> values;
    Uniform<OutputBuffer> output;
    EACP_SHADER(values, output)
};

float inputValue(int thread, int element)
{
    return (float) ((thread * 7 + element * 3) % 17 - 8) * 0.25f;
}

// Column-major, as the shader holds it: element (column, row) at
// column * rows + row.
struct Matrix
{
    int columns = 0;
    int rows = 0;
    Array<float, 16> elements {};

    float& at(int column, int row) { return elements[column * rows + row]; }
    float at(int column, int row) const { return elements[column * rows + row]; }
};

Matrix readReference(const Vector<float>& values, int first, int columns, int rows)
{
    auto matrix = Matrix {columns, rows};

    for (auto i = 0; i < columns * rows; ++i)
        matrix.elements[i] = values[first + i];

    return matrix;
}

Matrix transposed(const Matrix& m)
{
    auto result = Matrix {m.rows, m.columns};

    for (auto column = 0; column < m.columns; ++column)
        for (auto row = 0; row < m.rows; ++row)
            result.at(row, column) = m.at(column, row);

    return result;
}

Matrix product(const Matrix& left, const Matrix& right)
{
    auto result = Matrix {right.columns, left.rows};

    for (auto column = 0; column < right.columns; ++column)
    {
        for (auto row = 0; row < left.rows; ++row)
        {
            auto sum = 0.f;

            for (auto k = 0; k < left.columns; ++k)
            {
                auto term = left.at(k, row) * right.at(column, k);
                sum = k == 0 ? term : sum + term;
            }

            result.at(column, row) = sum;
        }
    }

    return result;
}

template <typename Combine>
Matrix elementwise(const Matrix& a, const Matrix& b, Combine combine)
{
    auto result = Matrix {a.columns, a.rows};

    for (auto i = 0; i < a.columns * a.rows; ++i)
        result.elements[i] = combine(a.elements[i], b.elements[i]);

    return result;
}

struct Reference
{
    void put(float value) { values.add(value); }

    void put(const Matrix& m)
    {
        for (auto i = 0; i < m.columns * m.rows; ++i)
            put(m.elements[i]);
    }

    void putColumn(const Matrix& m, int column)
    {
        for (auto row = 0; row < m.rows; ++row)
            put(m.at(column, row));
    }

    Vector<float> values;
};

Vector<float> shapeInputs(int stride)
{
    auto values = Vector<float> {};

    for (auto thread = 0; thread < threadCount; ++thread)
        for (auto element = 0; element < stride; ++element)
            values.add(inputValue(thread, element));

    return values;
}

template <int Columns, int Rows>
Vector<float> expectedShape(const Vector<float>& values)
{
    using Kernel = ShapeKernel<Columns, Rows>;
    auto reference = Reference {};
    auto cr = Columns * Rows;

    for (auto thread = 0; thread < threadCount; ++thread)
    {
        auto first = thread * Kernel::inputStride;
        auto a = readReference(values, first, Columns, Rows);
        auto b = readReference(values, first + cr, Columns, Rows);
        auto s = readReference(values, first + 2 * cr, Columns, Columns);
        auto v =
            readReference(values, first + 2 * cr + Columns * Columns, 1, Columns);
        auto w = readReference(
            values, first + 2 * cr + Columns * Columns + Columns, Rows, 1);

        auto plus = [](float x, float y) { return x + y; };
        auto minus = [](float x, float y) { return x - y; };
        auto twice = [](float x, float) { return 2.f * x; };
        auto half = [](float x, float) { return x * 0.5f; };
        auto quarter = [](float x, float) { return x / 4.f; };

        reference.put(product(a, v));
        reference.put(product(w, a));
        reference.put(elementwise(a, b, plus));
        reference.put(elementwise(a, b, minus));
        reference.put(elementwise(a, a, twice));
        reference.put(elementwise(a, a, half));
        reference.put(elementwise(a, a, quarter));
        reference.put(transposed(a));
        reference.put(product(a, transposed(b)));
        reference.put(product(transposed(a), b));
        reference.put(product(a, s));
        reference.putColumn(a, std::clamp(thread % 7 - 2, 0, Columns - 1));
        reference.putColumn(a, std::min(thread % 5, Columns - 1));
        reference.put(thread % 2 == 0 ? a : b);
    }

    return reference.values;
}

template <int Columns, int Rows>
void checkShape(
    const std::source_location& location = std::source_location::current())
{
    using Kernel = ShapeKernel<Columns, Rows>;

    for (const auto& options: batchings)
    {
        auto kernel = Kernel {};
        auto executor = Executor {kernel, options};
        check(executor.isValid(), executor.reason(), location);

        auto values = shapeInputs(Kernel::inputStride);
        auto output = Vector<float> {};
        output.resize(threadCount * Kernel::outputStride, sentinel);

        auto bindings = Bindings {};
        bindings.set(kernel.values, values);
        bindings.set(kernel.output, output);
        check(executor.dispatch(bindings, threadCount), "dispatch", location);

        auto expected = expectedShape<Columns, Rows>(values);
        check(expected.size() == output.size(), "the reference's size", location);
        check(output == expected,
              Strings::format("matrix {}x{}", Columns, Rows),
              location);
    }
}

// Per thread: A and B (C x R), v (C), w, u and t (R) in. Everything the
// interpreter sums a row at a time out, the last value through a variable that
// each assignment reads back.
template <int Columns, int Rows>
struct RowSumKernel final : ComputeKernel
{
    static constexpr int inputStride = 2 * Columns * Rows + Columns + 3 * Rows;
    static constexpr int outputStride =
        Rows + Columns + Columns * Columns + 3 + 5 * Rows + (Rows == 3 ? Rows : 0);

    RowSumKernel() { compile(); }

    void define() override
    {
        auto id = threadId();
        auto first = id * (unsigned) inputStride;
        auto cr = (unsigned) (Columns * Rows);
        auto rows = (unsigned) Rows;
        auto vectors = first + 2u * cr + (unsigned) Columns;

        auto a = readMatrix<Columns, Rows>(values, first);
        auto b = readMatrix<Columns, Rows>(values, first + cr);
        auto v = readVector<Columns>(values, first + 2u * cr);
        auto w = readVector<Rows>(values, vectors);
        auto u = readVector<Rows>(values, vectors + rows);
        auto t = readVector<Rows>(values, vectors + 2u * rows);

        auto store = [&](const UInt& at, const Float& value)
        { write(output, at, value); };
        auto out = Emitter<decltype(store)> {store, id * (unsigned) outputStride};

        out.put(a * v);
        out.put(w * a);
        out.put(transpose(a) * b);
        out.put(dot(w, u));
        out.put(length(w));
        out.put(distance(w, u));
        out.put(normalize(w));
        out.put(reflect(w, u));
        out.put(refract(w, u, t.x()));
        out.put(faceforward(w, u, t));

        if constexpr (Rows == 3)
            out.put(cross(w, u));

        auto kept = var(w);
        kept = reflect(kept.get(), u);
        kept = normalize(kept.get());
        out.put(kept.get());
    }

    Uniform<InputBuffer> values;
    Uniform<OutputBuffer> output;
    EACP_SHADER(values, output)
};

constexpr auto rowSumThreads = 1500;

std::uint32_t scrambled(int thread, int element)
{
    auto bits = (std::uint32_t) thread * 0x9e3779b1u + (std::uint32_t) element;
    bits = (bits ^ (bits >> 15)) * 0x85ebca6bu;
    bits = (bits ^ (bits >> 13)) * 0xc2b2ae35u;
    return bits ^ (bits >> 16);
}

// By thread: finite values that round, signed zeros alone, one special value
// in sixteen, one in two.
float rowSumInput(int thread, int element)
{
    using Limits = std::numeric_limits<float>;
    constexpr auto specials = std::array {0.f,
                                          -0.f,
                                          Limits::infinity(),
                                          -Limits::infinity(),
                                          Limits::quiet_NaN(),
                                          Limits::max(),
                                          -Limits::denorm_min(),
                                          1.f};

    auto bits = scrambled(thread, element);
    auto finite = ((float) (bits >> 12) / 1048576.f - 0.5f) * 3.7f;
    auto special = specials[(bits >> 8) % specials.size()];

    switch (thread % 4)
    {
        case 1:
            return bits % 2 == 0 ? 0.f : -0.f;
        case 2:
            return bits % 16 == 0 ? special : finite;
        case 3:
            return bits % 2 == 0 ? special : finite;
        default:
            return finite;
    }
}

// Vectors are one column.
float dotOf(const Matrix& a, const Matrix& b)
{
    auto sum = a.elements[0] * b.elements[0];

    for (auto i = 1; i < a.rows; ++i)
        sum = sum + a.elements[i] * b.elements[i];

    return sum;
}

float distanceOf(const Matrix& a, const Matrix& b)
{
    auto minus = [](float x, float y) { return x - y; };
    auto difference = elementwise(a, b, minus);
    return std::sqrt(dotOf(difference, difference));
}

Matrix normalizeOf(const Matrix& a)
{
    auto scale = 1.f / std::sqrt(dotOf(a, a));
    return elementwise(a, a, [&](float x, float) { return x * scale; });
}

Matrix reflectOf(const Matrix& incident, const Matrix& normal)
{
    auto twice = 2.f * dotOf(normal, incident);
    return elementwise(
        incident, normal, [&](float x, float n) { return x - twice * n; });
}

Matrix refractOf(const Matrix& incident, const Matrix& normal, float eta)
{
    auto cosine = dotOf(normal, incident);
    auto k = 1.f - eta * eta * (1.f - cosine * cosine);
    auto refracted = [&](float x, float n)
    { return k < 0.f ? 0.f : eta * x - (eta * cosine + std::sqrt(k)) * n; };
    return elementwise(incident, normal, refracted);
}

Matrix faceforwardOf(const Matrix& normal,
                     const Matrix& incident,
                     const Matrix& reference)
{
    auto facing = dotOf(reference, incident) < 0.f;
    return elementwise(
        normal, normal, [&](float n, float) { return facing ? n : -n; });
}

Matrix crossOf(const Matrix& a, const Matrix& b)
{
    auto result = Matrix {1, 3};

    for (auto i = 0; i < 3; ++i)
    {
        auto next = (i + 1) % 3;
        auto last = (i + 2) % 3;
        result.elements[i] = a.elements[next] * b.elements[last]
                             - a.elements[last] * b.elements[next];
    }

    return result;
}

template <int Columns, int Rows>
Vector<float> expectedRowSums(const Vector<float>& values)
{
    auto reference = Reference {};
    auto cr = Columns * Rows;

    for (auto thread = 0; thread < rowSumThreads; ++thread)
    {
        auto first = thread * RowSumKernel<Columns, Rows>::inputStride;
        auto vectors = first + 2 * cr + Columns;
        auto a = readReference(values, first, Columns, Rows);
        auto b = readReference(values, first + cr, Columns, Rows);
        auto v = readReference(values, first + 2 * cr, 1, Columns);
        auto w = readReference(values, vectors, 1, Rows);
        auto u = readReference(values, vectors + Rows, 1, Rows);
        auto t = readReference(values, vectors + 2 * Rows, 1, Rows);

        reference.put(product(a, v));
        reference.put(product(transposed(w), a));
        reference.put(product(transposed(a), b));
        reference.put(dotOf(w, u));
        reference.put(std::sqrt(dotOf(w, w)));
        reference.put(distanceOf(w, u));
        reference.put(normalizeOf(w));
        reference.put(reflectOf(w, u));
        reference.put(refractOf(w, u, t.elements[0]));
        reference.put(faceforwardOf(w, u, t));

        if constexpr (Rows == 3)
            reference.put(crossOf(w, u));

        reference.put(normalizeOf(reflectOf(w, u)));
    }

    return reference.values;
}

// IEEE 754 leaves a NaN's sign and payload open, so any NaN matches any other.
bool sameBitsOrBothNaN(const Vector<float>& a, const Vector<float>& b)
{
    if (a.size() != b.size())
        return false;

    for (auto i = 0; i < a.size(); ++i)
        if (!CpuComputeTests::sameBits(a[i], b[i])
            && !(std::isnan(a[i]) && std::isnan(b[i])))
            return false;

    return true;
}

template <int Columns, int Rows>
void checkRowSums(
    const std::source_location& location = std::source_location::current())
{
    using Kernel = RowSumKernel<Columns, Rows>;

    auto values = Vector<float> {};

    for (auto thread = 0; thread < rowSumThreads; ++thread)
        for (auto element = 0; element < Kernel::inputStride; ++element)
            values.add(rowSumInput(thread, element));

    auto expected = expectedRowSums<Columns, Rows>(values);

    for (const auto& options: batchings)
    {
        auto kernel = Kernel {};
        auto executor = Executor {kernel, options};
        check(executor.isValid(), executor.reason(), location);

        auto output = Vector<float> {};
        output.resize(rowSumThreads * Kernel::outputStride, sentinel);

        auto bindings = Bindings {};
        bindings.set(kernel.values, values);
        bindings.set(kernel.output, output);
        check(executor.dispatch(bindings, rowSumThreads), "dispatch", location);
        check(sameBitsOrBothNaN(output, expected),
              Strings::format("row sums {}x{}", Columns, Rows),
              location);
    }
}

// Eight values a lane loads, insertion-sorts in a private array and writes
// back: every lane's loops run a different number of times and read and
// write different elements.
struct SortKernel final : ComputeKernel
{
    SortKernel() { compile(); }

    void define() override
    {
        auto id = threadId();
        auto items = privateArray<Float, 8>();
        auto i = var(0);

        auto load = [&]
        {
            items.set(i.get(), input[id * 8u + toUInt(i.get())]);
            i += 1;
        };
        loop(i.get() < 8, load);

        auto k = var(1);
        auto insert = [&]
        {
            auto key = var(items[k.get()]);
            auto j = var(k.get() - 1);
            auto shift = [&]
            {
                items.set(j.get() + 1, items[j.get()]);
                j -= 1;
            };

            loop(j.get() >= 0 && items[j.get()] > key.get(), shift);
            items.set(j.get() + 1, key.get());
            k += 1;
        };
        loop(k.get() < 8, insert);

        auto o = var(0u);
        auto store = [&]
        {
            write(output, id * 8u + o.get(), items[o.get()]);
            o += 1u;
        };
        loop(o.get() < 8u, store);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, output)
};

float sortValue(int index)
{
    return (float) ((index * 37 + 11) % 23) - 9.5f;
}

// Thirty-two signed samples a lane bins into eight counters; a sample below 0
// or above 7 is clamped by the private array's index into the first or the
// last bin.
struct HistogramKernel final : ComputeKernel
{
    static constexpr int samples = 32;
    static constexpr int bins = 8;

    HistogramKernel() { compile(); }

    void define() override
    {
        auto id = threadId();
        auto counts = privateArray<UInt, bins>();
        auto i = var(0u);

        auto bin = [&]
        {
            auto sample = input[id * (unsigned) samples + i.get()];
            counts.set(sample, counts[sample] + 1u);
            i += 1u;
        };
        loop(i.get() < (unsigned) samples, bin);

        for (auto b = 0; b < bins; ++b)
            write(output, id * (unsigned) bins + (unsigned) b, counts[b]);
    }

    Uniform<IntInputBuffer> input;
    Uniform<UIntOutputBuffer> output;
    EACP_SHADER(input, output)
};

std::int32_t histogramSample(int index)
{
    return (index * 13 + index / 5) % 15 - 4;
}

// Reads and writes at indices past either end, signed and unsigned, and an
// array given its initial values.
struct ClampKernel final : ComputeKernel
{
    ClampKernel() { compile(); }

    void define() override
    {
        auto id = threadId();
        auto items = privateArray(constant(10.f), constant(20.f), constant(30.f));
        auto offset = toInt(id % 9u) - 4;
        auto far = id * 1000u;

        write(output, id * 6u, items[offset]);
        write(output, id * 6u + 1u, items[far]);

        items.set(offset, toFloat(id));
        write(output, id * 6u + 2u, items[0]);
        write(output, id * 6u + 3u, items[2]);

        items.set(far, -1.f);
        write(output, id * 6u + 4u, items[2]);

        auto flags = privateArray<Bool, 2>();
        flags.set(offset, true);
        write(output, id * 6u + 5u, toFloat(flags[0]) + 2.f * toFloat(flags[1]));
    }

    Uniform<OutputBuffer> output;
    EACP_SHADER(output)
};

Array<float, 6> expectedClamp(int thread)
{
    auto items = Array<float, 3> {10.f, 20.f, 30.f};
    auto offset = std::clamp(thread % 9 - 4, 0, 2);
    auto far = thread * 1000 > 2 ? 2 : thread * 1000;
    auto result = Array<float, 6> {};

    result[0] = items[offset];
    result[1] = items[far];
    items[offset] = (float) thread;
    result[2] = items[0];
    result[3] = items[2];
    items[far] = -1.f;
    result[4] = items[2];
    result[5] = std::clamp(thread % 9 - 4, 0, 1) == 0 ? 1.f : 2.f;
    return result;
}

// The i32 buffers: an element, the three record reads, negatives through every
// write, and a record read back from the output it was written to.
struct IntBufferKernel final : ComputeKernel
{
    IntBufferKernel() { compile(); }

    void define() override
    {
        auto id = threadId();
        auto one = input[id];
        auto pair = input.read2(id);
        auto triple = input.read3(id);
        auto quad = input.read4(id);
        auto sum = one + pair.x() + pair.y() + triple.z() + quad.w();

        write(scalars, id, -sum);
        write(
            records, id, int4(-quad.x(), quad.y() * 2, quad.z() * -3, quad.w() * 4));
        write2(pairs, id, int2(pair.x() - 100, pair.y() - 100));
        write3(triples, id, triple);
        write(scalars, id + (unsigned) threadCount, records.read4(id).x() + 7);
    }

    Uniform<IntInputBuffer> input;
    Uniform<IntOutputBuffer> scalars;
    Uniform<IntOutputBuffer> records;
    Uniform<IntOutputBuffer> pairs;
    Uniform<IntOutputBuffer> triples;
    EACP_SHADER(input, scalars, records, pairs, triples)
};

std::int32_t intInput(int index)
{
    return (index * 29) % 41 - 20;
}

template <typename T>
Vector<T> filled(int count, T value)
{
    auto values = Vector<T> {};
    values.resize(count, value);
    return values;
}

// Each input word read as a float, a signed and an unsigned integer.
struct SaturatingConversionKernel final : ComputeKernel
{
    static constexpr auto outputs = 4;

    SaturatingConversionKernel() { compile(); }

    void define() override
    {
        auto id = threadId();
        auto word = input[id];
        auto value = asFloat(word);
        auto at = id * (unsigned) outputs;

        write(output, at, toUInt(toInt(value)));
        write(output, at + 1u, toUInt(value));
        write(output, at + 2u, asUInt(toFloat(toInt(word))));
        write(output, at + 3u, asUInt(toFloat(word)));
    }

    Uniform<UIntInputBuffer> input;
    Uniform<UIntOutputBuffer> output;
    EACP_SHADER(input, output)
};

template <typename Integer>
std::uint32_t saturatedReference(float value)
{
    using Limits = std::numeric_limits<Integer>;

    if (std::isnan(value))
        return 0u;

    auto clamped =
        std::clamp((double) value, (double) Limits::min(), (double) Limits::max());
    return (std::uint32_t) (Integer) std::trunc(clamped);
}

// Rounds the magnitude to 24 significant bits, ties to even, in integers.
std::uint32_t nearestEvenReference(std::uint32_t magnitude, bool negative)
{
    if (magnitude == 0u)
        return 0u;

    auto excess = std::max((int) std::bit_width(magnitude) - 24, 0);
    auto unit = std::uint64_t {1} << excess;
    auto kept = std::uint64_t {magnitude} / unit;
    auto twiceRemainder = 2u * (std::uint64_t {magnitude} % unit);

    if (twiceRemainder > unit || (twiceRemainder == unit && kept % 2u == 1u))
        ++kept;

    auto rounded = std::ldexp((float) kept, excess);
    return std::bit_cast<std::uint32_t>(negative ? -rounded : rounded);
}

Vector<std::uint32_t> conversionInputs()
{
    using Limits = std::numeric_limits<float>;
    auto words = Vector<std::uint32_t> {};

    auto addBothSigns = [&](float value)
    {
        words.add(std::bit_cast<std::uint32_t>(value));
        words.add(std::bit_cast<std::uint32_t>(-value));
    };

    for (auto value: {0.f,
                      Limits::denorm_min(),
                      Limits::min(),
                      Limits::max(),
                      Limits::infinity(),
                      Limits::quiet_NaN()})
        addBothSigns(value);

    for (auto edge: {0.5f, 1.f, 2.f, 0x1p23f, 0x1p24f, 0x1p31f, 0x1p32f})
    {
        addBothSigns(std::nextafter(edge, 0.f));
        addBothSigns(edge);
        addBothSigns(std::nextafter(edge, Limits::infinity()));
    }

    for (auto word: {0x007fffffu,
                     0x7f800001u,
                     0xff800001u,
                     0x7fffffffu,
                     0xffffffffu,
                     0x80000001u})
        words.add(word);

    for (auto shift = 24; shift < 32; ++shift)
        for (auto offset = -3; offset <= 3; ++offset)
        {
            auto halfUnit = 1u << (shift - 24);
            auto word = (1u << shift) + (std::uint32_t) offset * halfUnit;

            for (auto nudge: {0u, 1u, ~0u})
            {
                words.add(word + nudge);
                words.add(0u - (word + nudge));
            }
        }

    for (auto i = 0; i < 2048; ++i)
    {
        words.add(scrambled(i, 0));
        addBothSigns((float) scrambled(i, 1) * 0x1p-20f);
        addBothSigns((float) scrambled(i, 2) * 1.25f);
    }

    return words;
}
} // namespace

auto tShapes2 = test("Types/matricesWithTwoColumnsMatchTheReference") = []
{
    checkShape<2, 2>();
    checkShape<2, 3>();
    checkShape<2, 4>();
};

auto tShapes3 = test("Types/matricesWithThreeColumnsMatchTheReference") = []
{
    checkShape<3, 2>();
    checkShape<3, 3>();
    checkShape<3, 4>();
};

auto tShapes4 = test("Types/matricesWithFourColumnsMatchTheReference") = []
{
    checkShape<4, 2>();
    checkShape<4, 3>();
    checkShape<4, 4>();
};

auto tRowSums = test("Types/rowSumsMatchAScalarReferenceBitForBit") = []
{
    checkRowSums<2, 2>();
    checkRowSums<2, 3>();
    checkRowSums<2, 4>();
    checkRowSums<3, 2>();
    checkRowSums<3, 3>();
    checkRowSums<3, 4>();
    checkRowSums<4, 2>();
    checkRowSums<4, 3>();
    checkRowSums<4, 4>();
};

auto tSort = test("Types/eachLaneSortsItsOwnPrivateArray") = []
{
    for (const auto& options: batchings)
    {
        auto kernel = SortKernel {};
        auto executor = Executor {kernel, options};
        check(executor.isValid(), executor.reason());

        auto input = Vector<float> {};

        for (auto i = 0; i < threadCount * 8; ++i)
            input.add(sortValue(i));

        auto output = filled(threadCount * 8, sentinel);
        auto bindings = Bindings {};
        bindings.set(kernel.input, input);
        bindings.set(kernel.output, output);
        check(executor.dispatch(bindings, threadCount));

        auto expected = input;

        for (auto thread = 0; thread < threadCount; ++thread)
            std::sort(expected.begin() + thread * 8,
                      expected.begin() + thread * 8 + 8);

        check(output == expected);
    }
};

auto tHistogram = test("Types/aHistogramClampsItsBinsIntoTheArray") = []
{
    using Kernel = HistogramKernel;

    for (const auto& options: batchings)
    {
        auto kernel = Kernel {};
        auto executor = Executor {kernel, options};
        check(executor.isValid(), executor.reason());

        auto input = Vector<std::int32_t> {};

        for (auto i = 0; i < threadCount * Kernel::samples; ++i)
            input.add(histogramSample(i));

        auto output = filled(threadCount * Kernel::bins, 0xdeadbeefu);
        auto bindings = Bindings {};
        bindings.set(kernel.input, input);
        bindings.set(kernel.output, output);
        check(executor.dispatch(bindings, threadCount));

        auto expected = filled(threadCount * Kernel::bins, 0u);

        for (auto thread = 0; thread < threadCount; ++thread)
        {
            for (auto s = 0; s < Kernel::samples; ++s)
            {
                auto sample = input[thread * Kernel::samples + s];
                ++expected[thread * Kernel::bins + std::clamp(sample, 0, 7)];
            }
        }

        check(output == expected);
    }
};

auto tClamp = test("Types/anIndexPastEitherEndReachesTheEndElement") = []
{
    auto kernel = ClampKernel {};
    auto executor = Executor {kernel};
    check(executor.isValid(), executor.reason());

    auto output = filled(threadCount * 6, sentinel);
    auto bindings = Bindings {};
    bindings.set(kernel.output, output);
    check(executor.dispatch(bindings, threadCount));

    auto mismatches = 0;

    for (auto thread = 0; thread < threadCount; ++thread)
    {
        auto expected = expectedClamp(thread);

        for (auto i = 0; i < 6; ++i)
            mismatches += output[thread * 6 + i] != expected[i];
    }

    check(mismatches == 0);
};

auto tIntBuffers = test("Types/intBuffersReadAndWriteSignedRecords") = []
{
    for (const auto& options: batchings)
    {
        auto kernel = IntBufferKernel {};
        auto executor = Executor {kernel, options};
        check(executor.isValid(), executor.reason());

        auto input = Vector<std::int32_t> {};

        for (auto i = 0; i < threadCount * 4; ++i)
            input.add(intInput(i));

        auto scalars = filled(threadCount * 2, std::int32_t {99});
        auto records = filled(threadCount * 4, std::int32_t {99});
        auto pairs = filled(threadCount * 2, std::int32_t {99});
        auto triples = filled(threadCount * 3, std::int32_t {99});

        auto bindings = Bindings {};
        bindings.set(kernel.input, input);
        bindings.set(kernel.scalars, scalars);
        bindings.set(kernel.records, records);
        bindings.set(kernel.pairs, pairs);
        bindings.set(kernel.triples, triples);
        check(executor.dispatch(bindings, threadCount));

        auto mismatches = 0;

        for (auto t = 0; t < threadCount; ++t)
        {
            auto sum = input[t] + input[2 * t] + input[2 * t + 1] + input[3 * t + 2]
                       + input[4 * t + 3];
            mismatches += scalars[t] != -sum;
            mismatches += records[4 * t] != -input[4 * t];
            mismatches += records[4 * t + 1] != 2 * input[4 * t + 1];
            mismatches += records[4 * t + 2] != -3 * input[4 * t + 2];
            mismatches += records[4 * t + 3] != 4 * input[4 * t + 3];
            mismatches += pairs[2 * t] != input[2 * t] - 100;
            mismatches += pairs[2 * t + 1] != input[2 * t + 1] - 100;

            for (auto c = 0; c < 3; ++c)
                mismatches += triples[3 * t + c] != input[3 * t + c];

            mismatches += scalars[threadCount + t] != -input[4 * t] + 7;
        }

        check(mismatches == 0);
    }
};

auto tSaturatingConversions =
    test("Types/conversionsMatchAScalarReferenceBitForBit") = []
{
    using Kernel = SaturatingConversionKernel;
    auto input = conversionInputs();

    for (const auto& options: batchings)
    {
        auto kernel = Kernel {};
        auto executor = Executor {kernel, options};
        check(executor.isValid(), executor.reason());

        auto output = filled(input.size() * Kernel::outputs, 0xdeadbeefu);
        auto bindings = Bindings {};
        bindings.set(kernel.input, input);
        bindings.set(kernel.output, output);
        check(executor.dispatch(bindings, input.size()));

        auto mismatches = 0;

        for (auto i = 0; i < input.size(); ++i)
        {
            auto word = input[i];
            auto value = std::bit_cast<float>(word);
            auto negative = word >= 0x80000000u;
            auto magnitude = negative ? 0u - word : word;
            auto at = i * Kernel::outputs;

            mismatches += output[at] != saturatedReference<std::int32_t>(value);
            mismatches += output[at + 1] != saturatedReference<std::uint32_t>(value);
            mismatches +=
                output[at + 2] != nearestEvenReference(magnitude, negative);
            mismatches += output[at + 3] != nearestEvenReference(word, false);
        }

        check(mismatches == 0);
    }
};

auto tBareGraph = test("Types/aBareGraphsArrayElementPlans") = []
{
    auto graph = ShaderGraph {};
    auto output = graph.addStorageBuffer(BufferAccess::Write, ValueType::UInt);
    auto thread = graph.addThreadId();
    auto slot =
        graph.addArrayVariable(ValueType::UInt, 4, graph.addZero(ValueType::UInt));
    graph.assignElement(slot, thread, thread);
    graph.addStore(
        output, thread, graph.addVarElementRead(slot, graph.addUIntConstant(3u)));

    auto executor = Executor {graph};
    check(executor.isValid(), executor.reason());

    auto words = filled(8, 0xdeadbeefu);
    auto bindings = Bindings {};
    bindings.set(UIntOutputBuffer {&graph, output}, words);
    check(executor.dispatch(bindings, 8));

    auto expected = Vector<std::uint32_t> {0u, 0u, 0u, 3u, 4u, 5u, 6u, 7u};
    check(words == expected);
};

auto tNoAllocation = test("Types/aDispatchAfterTheFirstAllocatesNothing") = []
{
    auto shape = ShapeKernel<3, 2> {};
    auto sort = SortKernel {};
    auto histogram = HistogramKernel {};
    auto ints = IntBufferKernel {};
    auto shapeExecutor = Executor {shape};
    auto sortExecutor = Executor {sort};
    auto histogramExecutor = Executor {histogram};
    auto intExecutor = Executor {ints};

    auto shapeInput = shapeInputs(ShapeKernel<3, 2>::inputStride);
    auto shapeOutput = filled(threadCount * ShapeKernel<3, 2>::outputStride, 0.f);
    auto sortInput = filled(threadCount * 8, 1.f);
    auto sortOutput = filled(threadCount * 8, 0.f);
    auto samples = filled(threadCount * HistogramKernel::samples, std::int32_t {3});
    auto counts = filled(threadCount * HistogramKernel::bins, 0u);
    auto intInputs = filled(threadCount * 4, std::int32_t {5});
    auto intScalars = filled(threadCount * 2, std::int32_t {0});
    auto intRecords = filled(threadCount * 4, std::int32_t {0});
    auto intPairs = filled(threadCount * 2, std::int32_t {0});
    auto intTriples = filled(threadCount * 3, std::int32_t {0});

    auto shapeBindings = Bindings {};
    shapeBindings.set(shape.values, shapeInput);
    shapeBindings.set(shape.output, shapeOutput);

    auto sortBindings = Bindings {};
    sortBindings.set(sort.input, sortInput);
    sortBindings.set(sort.output, sortOutput);

    auto histogramBindings = Bindings {};
    histogramBindings.set(histogram.input, samples);
    histogramBindings.set(histogram.output, counts);

    auto intBindings = Bindings {};
    intBindings.set(ints.input, intInputs);
    intBindings.set(ints.scalars, intScalars);
    intBindings.set(ints.records, intRecords);
    intBindings.set(ints.pairs, intPairs);
    intBindings.set(ints.triples, intTriples);

    auto dispatchAll = [&]
    {
        return shapeExecutor.dispatch(shapeBindings, threadCount)
               && sortExecutor.dispatch(sortBindings, threadCount)
               && histogramExecutor.dispatch(histogramBindings, threadCount)
               && intExecutor.dispatch(intBindings, threadCount);
    };

    auto warmedUp = dispatchAll();

    ExecutorTests::allocationsCounted = 0;
    ExecutorTests::countingHeap = true;
    auto ran = dispatchAll();
    ExecutorTests::countingHeap = false;

    check(warmedUp);
    check(ran);
    check(ExecutorTests::allocationsCounted.load() == 0);
};
} // namespace TypesTests
