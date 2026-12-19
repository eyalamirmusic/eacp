#include "PackedVertex.h"

#include <algorithm>
#include <cmath>

namespace eacp::GPU
{
namespace
{
std::int16_t toSignedNormalized(float value)
{
    const auto clamped = std::clamp(value, -1.0f, 1.0f);

    return (std::int16_t) std::lround(clamped * 32767.0f);
}

std::uint8_t toUnsignedNormalized(float value)
{
    return (std::uint8_t) std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f);
}
} // namespace

UNorm8x4 UNorm8x4::fromFloats(float x, float y, float z, float w)
{
    return {{toUnsignedNormalized(x),
             toUnsignedNormalized(y),
             toUnsignedNormalized(z),
             toUnsignedNormalized(w)}};
}

Float16x2 Float16x2::from(float x, float y)
{
    return {{halfFromFloat(x), halfFromFloat(y)}};
}

Float16x4 Float16x4::from(float x, float y, float z, float w)
{
    return {
        {halfFromFloat(x), halfFromFloat(y), halfFromFloat(z), halfFromFloat(w)}};
}

SNorm16x2 SNorm16x2::from(float x, float y)
{
    return {{toSignedNormalized(x), toSignedNormalized(y)}};
}

SNorm16x4 SNorm16x4::from(float x, float y, float z, float w)
{
    return {{toSignedNormalized(x),
             toSignedNormalized(y),
             toSignedNormalized(z),
             toSignedNormalized(w)}};
}
} // namespace eacp::GPU
