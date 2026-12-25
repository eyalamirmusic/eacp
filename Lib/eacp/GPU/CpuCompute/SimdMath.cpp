#include "SimdMath.h"

#include <ESIMD/ESIMD.h>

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
} // namespace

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
