#pragma once

namespace eacp
{
// [start, start + length): empty when length is zero, whatever start is.
template <typename T>
struct Range
{
    constexpr bool empty() const { return length == T {}; }

    // One-past-the-last element.
    constexpr T end() const { return start + length; }

    constexpr bool contains(T value) const
    {
        return value >= start && value < end();
    }

    constexpr bool operator==(const Range& other) const = default;

    T start {};
    T length {};
};
} // namespace eacp
