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
} // namespace

void sin(Word* out, const Word* in, int count)
{
    mapThroughFloats(out, in, count, esimd::fastSin);
}

void cos(Word* out, const Word* in, int count)
{
    mapThroughFloats(out, in, count, esimd::fastCos);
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

void selectKernels()
{
    auto value = 0.f;

    for (auto kernel: {esimd::fastSin,
                       esimd::fastCos,
                       esimd::tanh,
                       esimd::exp,
                       esimd::exp2,
                       esimd::log,
                       esimd::log2})
        kernel(&value, &value, 0);
}
} // namespace eacp::GPU::CpuCompute::SimdMath
