#pragma once

#include "ThreadUtils.h"

#include <algorithm>
#include <cstdint>
#include <initializer_list>

namespace eacp::Threads::Detail
{
struct RealtimeConstraint
{
    double periodMs = 0.0;
    double computationMs = 0.0;
    double constraintMs = 0.0;
};

inline constexpr double fallbackComputationMs = 10.0;
inline constexpr int defaultRealtimeLevel = 5;
inline constexpr int realtimeLevelCount = 10;

inline RealtimeConstraint realtimeConstraintFor(const RealtimeOptions& options)
{
    auto firstSet = [](std::initializer_list<double> values, double fallback)
    {
        for (auto value: values)
            if (value > 0.0)
                return value;

        return fallback;
    };

    auto computation = firstSet(
        {options.processingTimeMs, options.maxProcessingTimeMs, options.periodMs},
        fallbackComputationMs);

    return {options.periodMs > 0.0 ? options.periodMs : 0.0,
            computation,
            firstSet({options.maxProcessingTimeMs}, computation)};
}

inline std::uint32_t machTicksFromMilliseconds(double milliseconds,
                                               std::uint32_t numer,
                                               std::uint32_t denom)
{
    auto nanoseconds = milliseconds * 1'000'000.0;
    return static_cast<std::uint32_t>(nanoseconds * denom / numer);
}

inline int realtimeSchedulerPriority(int minimum, int maximum)
{
    auto low = std::max(0, minimum);
    auto high = std::max(1, maximum);
    return low + defaultRealtimeLevel * (high - low) / realtimeLevelCount;
}
} // namespace eacp::Threads::Detail
