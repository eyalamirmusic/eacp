#pragma once

#include "../Utils/Time.h"
#include "MachineUsage.h"

namespace eacp::Platform::Detail
{
// Summed over every core.
struct SystemCpuTicks
{
    std::uint64_t busy = 0;
    std::uint64_t total = 0;
};

struct CpuTimes
{
    Time::Instant readAt;
    std::optional<Time::Nanoseconds> process = std::nullopt;
    std::optional<SystemCpuTicks> system = std::nullopt;
};

// Right across one wrap; two between readings count as one.
std::uint64_t advanceWrappingCounter(std::uint64_t widened,
                                     std::uint32_t previous,
                                     std::uint32_t current);

std::optional<Time::Nanoseconds> readProcessCpuTime();
std::optional<SystemCpuTicks> readSystemCpuTicks();

CpuLoad calculateCpuLoad(const CpuTimes& earlier, const CpuTimes& later);

// Where the next load is measured from: current, but previous for a reading
// that failed or, for the process, that no time separates from it.
CpuTimes nextStartingTimes(const CpuTimes& previous, const CpuTimes& current);
} // namespace eacp::Platform::Detail
