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

// The sign of a / b - c / d, exactly, for a, c >= 0 and b, d > 0.
inline int
    compareFractions(std::int64_t a, std::int64_t b, std::int64_t c, std::int64_t d)
{
    auto sign = 1;

    while (true)
    {
        auto wholeA = a / b;
        auto wholeC = c / d;

        if (wholeA != wholeC)
            return wholeA < wholeC ? -sign : sign;

        a -= wholeA * b;
        c -= wholeC * d;

        if (a == 0 || c == 0)
            return a == c ? 0 : (a == 0 ? -sign : sign);

        auto nextA = b;
        b = a;
        a = nextA;
        auto nextC = d;
        d = c;
        c = nextC;
        sign = -sign;
    }
}
} // namespace eacp::Canvas::FixedPoint
