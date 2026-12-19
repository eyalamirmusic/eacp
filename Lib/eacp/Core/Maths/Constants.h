#pragma once

#include <concepts>

namespace eacp::Maths
{
namespace detail
{
inline constexpr auto exactPi = 3.14159265358979323846264338327950288L;
} // namespace detail

constexpr auto pi = (float) detail::exactPi;
constexpr auto twoPi = 2.f * pi;
constexpr auto halfPi = 0.5f * pi;

// Below this length normalize() gives a zero vector.
constexpr auto epsilon = 1.e-6f;

constexpr auto tolerance = 1.e-5f;

template <std::floating_point T>
constexpr T radians(T degreeValue)
{
    return degreeValue * (T) (detail::exactPi / 180.L);
}

template <std::floating_point T>
constexpr T degrees(T radianValue)
{
    return radianValue * (T) (180.L / detail::exactPi);
}

template <std::floating_point T>
constexpr T magnitude(T value)
{
    return value < T {} ? -value : value;
}

// Never true for a NaN.
template <std::floating_point T>
constexpr bool nearlyEqual(T a, T b, T allowed = (T) tolerance)
{
    return magnitude(a - b) <= allowed;
}
} // namespace eacp::Maths
