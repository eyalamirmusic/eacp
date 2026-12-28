#pragma once

#include "../Utils/Pimpl.h"

#include <cstdint>
#include <optional>

namespace eacp::Platform
{

// A figure is empty where the platform does not report it; the web reports none.
struct MemoryUsage
{
    // What Activity Monitor, Task Manager or top shows for this process.
    std::optional<std::uint64_t> processBytes = std::nullopt;
    // The total less what the system could hand out without swapping.
    std::optional<std::uint64_t> systemUsedBytes = std::nullopt;
    std::optional<std::uint64_t> systemTotalBytes = std::nullopt;
};

MemoryUsage getMemoryUsage();

// A figure is also empty when its clock has not moved between two readings.
struct CpuLoad
{
    // 2.5 is this process keeping two and a half cores busy.
    std::optional<double> processCores = std::nullopt;
    // The busy share of the whole machine, 0 to 1. Android reports none.
    std::optional<double> systemFraction = std::nullopt;
};

// The load between two calls, the first measured from construction. Windows
// counts CPU time in 15.6 ms ticks: calls closer together read in whole ticks.
// Apple rations fresh machine counters across all programs: if `systemFraction`
// is empty, call again later.
class CpuLoadMeter
{
public:
    CpuLoadMeter();

    // After a failed reading, the next load is measured from the last good one.
    CpuLoad measureSinceLastCall();

private:
    struct Impl;
    Pimpl<Impl> impl;
};

} // namespace eacp::Platform
