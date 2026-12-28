#include "MachineUsagePlatform.h"

#include "../Utils/WinInclude.h"

#include <psapi.h>

namespace eacp::Platform
{
namespace
{
std::uint64_t readFileTimeTicks(const FILETIME& time)
{
    constexpr auto bitsInLowDateTime = 32;

    const auto high = static_cast<std::uint64_t>(time.dwHighDateTime);
    return (high << bitsInLowDateTime) | time.dwLowDateTime;
}

template <typename Counters>
std::optional<Counters> readMemoryCounters()
{
    auto counters = Counters {};
    auto* countersOut = reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters);

    if (!GetProcessMemoryInfo(GetCurrentProcess(), countersOut, sizeof(counters)))
        return {};

    return counters;
}

// Task Manager's "Memory" column, which Windows reports from the 22H2 updates
// of September 2023 on. Before them, the whole working set: the same resident
// memory plus the pages shared with other processes, DLL code among them.
std::optional<std::uint64_t> readProcessBytes()
{
    if (const auto counters = readMemoryCounters<PROCESS_MEMORY_COUNTERS_EX2>())
        return counters->PrivateWorkingSetSize;

    if (const auto counters = readMemoryCounters<PROCESS_MEMORY_COUNTERS>())
        return counters->WorkingSetSize;

    return {};
}
} // namespace

std::optional<Time::Nanoseconds> Detail::readProcessCpuTime()
{
    constexpr auto nanosecondsPerFileTimeTick = std::int64_t {100};

    auto creation = FILETIME {};
    auto exit = FILETIME {};
    auto kernel = FILETIME {};
    auto user = FILETIME {};

    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user))
        return {};

    const auto ticks = static_cast<std::int64_t>(readFileTimeTicks(kernel)
                                                 + readFileTimeTicks(user));
    return Time::Nanoseconds {ticks * nanosecondsPerFileTimeTick};
}

std::optional<Detail::SystemCpuTicks> Detail::readSystemCpuTicks()
{
    auto idle = FILETIME {};
    auto kernelAndIdle = FILETIME {};
    auto user = FILETIME {};

    if (!GetSystemTimes(&idle, &kernelAndIdle, &user))
        return {};

    const auto total = readFileTimeTicks(kernelAndIdle) + readFileTimeTicks(user);
    return SystemCpuTicks {.busy = total - readFileTimeTicks(idle), .total = total};
}

MemoryUsage getMemoryUsage()
{
    auto usage = MemoryUsage {.processBytes = readProcessBytes()};

    auto status = MEMORYSTATUSEX {};
    status.dwLength = sizeof(status);

    if (GlobalMemoryStatusEx(&status))
    {
        usage.systemUsedBytes = status.ullTotalPhys - status.ullAvailPhys;
        usage.systemTotalBytes = status.ullTotalPhys;
    }

    return usage;
}
} // namespace eacp::Platform
