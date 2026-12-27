#pragma once

#include "LaneKernels.h"

#include <bit>
#include <cstdint>
#include <cstring>

namespace eacp::GPU::CpuCompute
{
namespace Lanes
{
constexpr float toFloat(Word word)
{
    return std::bit_cast<float>(word);
}

constexpr Word toWord(float value)
{
    return std::bit_cast<Word>(value);
}

constexpr std::int32_t toSigned(Word word)
{
    return std::bit_cast<std::int32_t>(word);
}

constexpr Word fromSigned(std::int32_t value)
{
    return std::bit_cast<Word>(value);
}

constexpr Word maskOf(bool condition)
{
    return Word {0} - static_cast<Word>(condition);
}

// -0 orders below +0. Where one operand is NaN the result is the other, and
// where both are, `a`.
constexpr float minimum(float a, float b)
{
    if (a == b)
        return toFloat(toWord(a) | toWord(b));

    if (b != b)
        return a;

    return a < b ? a : b;
}

constexpr float maximum(float a, float b)
{
    if (a == b)
        return toFloat(toWord(a) & toWord(b));

    if (b != b)
        return a;

    return a > b ? a : b;
}

inline void copy(Word* out, const Word* in, int count)
{
    std::memcpy(out, in, sizeof(Word) * static_cast<std::size_t>(count));
}

constexpr void fill(Word* out, Word value, int count)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = value;
}

constexpr bool anyActive(const Word* mask, int count)
{
    auto combined = Word {0};

    for (auto lane = 0; lane < count; ++lane)
        combined |= mask[lane];

    return combined != 0;
}

constexpr void intersect(Word* out, const Word* a, const Word* b, int count)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = a[lane] & b[lane];
}

constexpr void
    intersectComplement(Word* out, const Word* a, const Word* b, int count)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = a[lane] & ~b[lane];
}

constexpr void clearWhere(Word* out, const Word* cleared, int count)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] &= ~cleared[lane];
}

template <typename Function>
void mapFloats(Word* out, const Word* a, int count, Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = toWord(function(toFloat(a[lane])));
}

// The update forms' values row must not overlap an operand row.
template <typename Function>
void updateFloats(Word* __restrict values,
                  const Word* __restrict a,
                  int count,
                  Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        values[lane] = toWord(function(toFloat(values[lane]), toFloat(a[lane])));
}

template <typename Function>
void updateFloats(Word* __restrict values,
                  const Word* __restrict a,
                  const Word* __restrict b,
                  int count,
                  Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        values[lane] = toWord(
            function(toFloat(values[lane]), toFloat(a[lane]), toFloat(b[lane])));
}

template <typename Function>
void updateFloats(Word* __restrict values,
                  const Word* __restrict a,
                  const Word* __restrict b,
                  const Word* __restrict c,
                  int count,
                  Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        values[lane] = toWord(function(toFloat(values[lane]),
                                       toFloat(a[lane]),
                                       toFloat(b[lane]),
                                       toFloat(c[lane])));
}

// Term 0 overwrites the sum, later terms add to it.
inline void
    accumulateProduct(Word* sum, const Word* a, const Word* b, int term, int count)
{
    const auto& kernels = laneKernels();
    auto accumulate = term == 0 ? kernels.multiplyF : kernels.addProduct;
    accumulate(sum, a, b, count);
}

template <typename Function>
void mapWords(Word* out, const Word* a, int count, Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = function(a[lane]);
}

template <typename Function>
void zipWords(Word* out, const Word* a, const Word* b, int count, Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = function(a[lane], b[lane]);
}

template <typename Function>
void zipSigned(Word* out, const Word* a, const Word* b, int count, Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = fromSigned(function(toSigned(a[lane]), toSigned(b[lane])));
}
} // namespace Lanes
} // namespace eacp::GPU::CpuCompute
