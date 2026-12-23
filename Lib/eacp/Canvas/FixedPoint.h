#pragma once

#include <cstdint>

namespace eacp::Canvas::FixedPoint
{
inline std::int64_t floorDiv(std::int64_t a, std::int64_t b)
{
    if (b < 0)
    {
        a = -a;
        b = -b;
    }

    auto quotient = a / b;
    return (a % b != 0 && a < 0) ? quotient - 1 : quotient;
}

inline std::int64_t roundDiv(std::int64_t a, std::int64_t b)
{
    if (b < 0)
    {
        a = -a;
        b = -b;
    }

    return floorDiv(2 * a + b, 2 * b);
}

inline std::int64_t abs(std::int64_t v)
{
    return v < 0 ? -v : v;
}
} // namespace eacp::Canvas::FixedPoint
