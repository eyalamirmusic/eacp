#pragma once

#include <compare>
#include <cstdint>

namespace eacp::Time
{
// A point on std::chrono::steady_clock; Instant {} is the clock's epoch.
struct Instant
{
    std::int64_t nanoseconds = 0;

    static Instant now();

    constexpr double secondsSinceClockEpoch() const
    {
        return (double) nanoseconds / 1e9;
    }

    friend constexpr auto operator<=>(Instant, Instant) = default;
};
} // namespace eacp::Time
