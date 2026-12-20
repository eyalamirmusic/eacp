#include "TemporalJitter.h"

#include <algorithm>
#include <cmath>

namespace eacp::GPU
{
float haltonValue(int index, int base)
{
    if (index <= 0 || base < 2)
        return 0.f;

    auto result = 0.f;
    auto fraction = 1.f;

    while (index > 0)
    {
        fraction /= (float) base;
        result += fraction * (float) (index % base);
        index /= base;
    }

    return result;
}

int temporalJitterPhaseCount(int inputWidth, int outputWidth)
{
    constexpr auto phasesAtNativeSize = 8.f;

    if (inputWidth <= 0 || outputWidth <= 0)
        return (int) phasesAtNativeSize;

    auto ratio = (float) outputWidth / (float) inputWidth;
    auto phases = (int) std::ceil(phasesAtNativeSize * ratio * ratio);
    return std::max(phases, (int) phasesAtNativeSize);
}

Maths::Vec2 temporalJitter(int frameIndex, int phaseCount)
{
    auto phases = std::max(phaseCount, 1);
    auto index = ((frameIndex % phases) + phases) % phases + 1;
    return {haltonValue(index, 2) - 0.5f, haltonValue(index, 3) - 0.5f};
}

Maths::Vec2
    temporalJitterInClipSpace(const Maths::Vec2& jitter, int width, int height)
{
    if (width <= 0 || height <= 0)
        return {};

    return {2.f * jitter.x / (float) width, -2.f * jitter.y / (float) height};
}
} // namespace eacp::GPU
