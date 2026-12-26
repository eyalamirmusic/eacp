#include "SimdMath.h"

#include <ESIMD/ESIMD.h>
#include <ESIMD/Vector.h>

#include <algorithm>
#include <array>
#include <cstring>

namespace eacp::GPU::CpuCompute::SimdMath
{
namespace
{
using FloatKernel = void (*)(const float*, float*, int);

constexpr auto floatsPerBlock = 256;

void mapThroughFloats(Word* out, const Word* in, int count, FloatKernel kernel)
{
    alignas(64) std::array<float, floatsPerBlock> floats;

    for (auto first = 0; first < count; first += floatsPerBlock)
    {
        auto lanes = std::min(floatsPerBlock, count - first);
        auto bytes = sizeof(Word) * static_cast<std::size_t>(lanes);

        std::memcpy(floats.data(), in + first, bytes);
        kernel(floats.data(), floats.data(), lanes);
        std::memcpy(out + first, floats.data(), bytes);
    }
}

using FloatPairKernel = void (*)(const float*, const float*, float*, int);

void zipThroughFloats(
    Word* out, const Word* a, const Word* b, int count, FloatPairKernel kernel)
{
    alignas(64) std::array<float, floatsPerBlock> left;
    alignas(64) std::array<float, floatsPerBlock> right;

    for (auto first = 0; first < count; first += floatsPerBlock)
    {
        auto lanes = std::min(floatsPerBlock, count - first);
        auto bytes = sizeof(Word) * static_cast<std::size_t>(lanes);

        std::memcpy(left.data(), a + first, bytes);
        std::memcpy(right.data(), b + first, bytes);
        kernel(left.data(), right.data(), left.data(), lanes);
        std::memcpy(out + first, left.data(), bytes);
    }
}

template <typename Function, typename... Rows>
void combineRows(Word* out, int count, Function function, const Rows*... rows)
{
    using esimd::F32;
    using esimd::U32;

    auto combineRegister = [&](int lane)
    {
        U32::store(out + lane,
                   function(F32::fromBits(U32::load(rows + lane))...).asUnsigned());
    };

    constexpr auto lanesPerStep = 4 * U32::lanes;
    auto lane = 0;

    for (; lane + lanesPerStep <= count; lane += lanesPerStep)
    {
        combineRegister(lane);
        combineRegister(lane + U32::lanes);
        combineRegister(lane + 2 * U32::lanes);
        combineRegister(lane + 3 * U32::lanes);
    }

    for (; lane + U32::lanes <= count; lane += U32::lanes)
        combineRegister(lane);

    if (auto rest = count - lane; rest > 0)
        esimd::storePartial(
            out + lane,
            function(F32::fromBits(esimd::loadPartial(rows + lane, rest))...)
                .asUnsigned(),
            rest);
}
} // namespace

void minimum(Word* out, const Word* a, const Word* b, int count)
{
    using esimd::F32;
    combineRows(out, count, [](F32 x, F32 y) { return F32::fmin(x, y); }, a, b);
}

void maximum(Word* out, const Word* a, const Word* b, int count)
{
    using esimd::F32;
    combineRows(out, count, [](F32 x, F32 y) { return F32::fmax(x, y); }, a, b);
}

void clamp(Word* out, const Word* x, const Word* low, const Word* high, int count)
{
    using esimd::F32;

    combineRows(
        out,
        count,
        [](F32 value, F32 least, F32 most)
        { return F32::fmin(F32::fmax(value, least), most); },
        x,
        low,
        high);
}

void sin(Word* out, const Word* in, int count)
{
    mapThroughFloats(out, in, count, esimd::fastSin);
}

void cos(Word* out, const Word* in, int count)
{
    mapThroughFloats(out, in, count, esimd::fastCos);
}

void tan(Word* out, const Word* in, int count)
{
    mapThroughFloats(out, in, count, esimd::tan);
}

void atan(Word* out, const Word* in, int count)
{
    mapThroughFloats(out, in, count, esimd::atan);
}

void tanh(Word* out, const Word* in, int count)
{
    mapThroughFloats(out, in, count, esimd::tanh);
}

void exp(Word* out, const Word* in, int count)
{
    mapThroughFloats(out, in, count, esimd::exp);
}

void exp2(Word* out, const Word* in, int count)
{
    mapThroughFloats(out, in, count, esimd::exp2);
}

void log(Word* out, const Word* in, int count)
{
    mapThroughFloats(out, in, count, esimd::log);
}

void log2(Word* out, const Word* in, int count)
{
    mapThroughFloats(out, in, count, esimd::log2);
}

void log10(Word* out, const Word* in, int count)
{
    mapThroughFloats(out, in, count, esimd::log10);
}

void pow(Word* out, const Word* base, const Word* exponent, int count)
{
    zipThroughFloats(out, base, exponent, count, esimd::pow);
}

void atan2(Word* out, const Word* y, const Word* x, int count)
{
    zipThroughFloats(out, y, x, count, esimd::atan2);
}

void selectKernels()
{
    auto value = 0.f;

    for (auto kernel: {esimd::fastSin,
                       esimd::fastCos,
                       esimd::tan,
                       esimd::atan,
                       esimd::tanh,
                       esimd::exp,
                       esimd::exp2,
                       esimd::log,
                       esimd::log2,
                       esimd::log10})
        kernel(&value, &value, 0);

    for (auto kernel: {esimd::pow, esimd::atan2})
        kernel(&value, &value, &value, 0);
}
} // namespace eacp::GPU::CpuCompute::SimdMath
