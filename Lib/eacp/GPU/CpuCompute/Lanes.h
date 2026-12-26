#pragma once

#include "Word.h"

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

constexpr void blend(Word* out, const Word* value, const Word* mask, int count)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = (value[lane] & mask[lane]) | (out[lane] & ~mask[lane]);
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

constexpr void select(Word* out,
                      const Word* mask,
                      const Word* whenTrue,
                      const Word* whenFalse,
                      int count)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = (whenTrue[lane] & mask[lane]) | (whenFalse[lane] & ~mask[lane]);
}

template <typename Function>
void mapFloats(Word* out, const Word* a, int count, Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = toWord(function(toFloat(a[lane])));
}

template <typename Function>
void zipFloats(Word* out, const Word* a, const Word* b, int count, Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = toWord(function(toFloat(a[lane]), toFloat(b[lane])));
}

template <typename Function>
void zipFloats3(Word* out,
                const Word* a,
                const Word* b,
                const Word* c,
                int count,
                Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] =
            toWord(function(toFloat(a[lane]), toFloat(b[lane]), toFloat(c[lane])));
}

// The update forms' values row must not overlap an operand row.
template <typename Function>
void updateFloats(Word* __restrict values, int count, Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        values[lane] = toWord(function(toFloat(values[lane])));
}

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
    if (term == 0)
        zipFloats(sum, a, b, count, [](float x, float y) { return x * y; });
    else
        updateFloats(sum,
                     a,
                     b,
                     count,
                     [](float total, float x, float y) { return total + x * y; });
}

template <typename Function>
void compareFloats(
    Word* out, const Word* a, const Word* b, int count, Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = maskOf(function(toFloat(a[lane]), toFloat(b[lane])));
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

template <typename Function>
void compareWords(
    Word* out, const Word* a, const Word* b, int count, Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = maskOf(function(a[lane], b[lane]));
}

template <typename Function>
void compareSigned(
    Word* out, const Word* a, const Word* b, int count, Function function)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = maskOf(function(toSigned(a[lane]), toSigned(b[lane])));
}
} // namespace Lanes
} // namespace eacp::GPU::CpuCompute
