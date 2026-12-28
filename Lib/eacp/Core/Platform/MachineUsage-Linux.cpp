#include "MachineUsagePlatform.h"

#include "../Utils/Containers.h"
#include "../Utils/Files.h"
#include "../Utils/Strings.h"

#include <algorithm>
#include <numeric>
#include <unistd.h>

namespace eacp::Platform
{
namespace
{
Vector<std::uint64_t> parseNumbersIn(std::string_view line)
{
    auto numbers = Vector<std::uint64_t> {};

    for (const auto& word: Strings::split(Strings::trimmedView(line), ' '))
    {
        if (const auto number = Strings::tryParse<std::uint64_t>(word))
            numbers.add(*number);
    }

    return numbers;
}

std::optional<std::uint64_t> readMemInfoBytes(std::string_view memInfo,
                                              std::string_view field)
{
    constexpr auto bytesPerKibibyte = std::uint64_t {1024};

    const auto kibibytes = parseNumbersIn(Strings::lineContaining(memInfo, field));

    if (kibibytes.empty())
        return {};

    return kibibytes.front() * bytesPerKibibyte;
}

std::optional<std::uint64_t> readResidentProcessBytes()
{
    constexpr auto residentIndex = 1;

    const auto pages = parseNumbersIn(Files::readFile("/proc/self/statm"));

    if (pages.size() <= residentIndex)
        return {};

    const auto pageBytes = static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE));
    return pages[residentIndex] * pageBytes;
}
} // namespace

// The first line of /proc/stat is "cpu" and the ticks spent in user, nice,
// system, idle, iowait, irq, softirq and steal, then guest time, which user
// already includes.
std::optional<Detail::SystemCpuTicks> Detail::readSystemCpuTicks()
{
    constexpr auto countedFields = 8;
    constexpr auto idleIndex = 3;
    constexpr auto ioWaitIndex = 4;

    const auto stat = Files::readFile("/proc/stat");
    const auto ticks = parseNumbersIn(Strings::lineContaining(stat, "cpu "));

    if (ticks.size() < countedFields)
        return {};

    const auto total = std::accumulate(
        ticks.begin(), ticks.begin() + countedFields, std::uint64_t {0});
    const auto idle = ticks[idleIndex] + ticks[ioWaitIndex];

    return SystemCpuTicks {.busy = total - idle, .total = total};
}

MemoryUsage getMemoryUsage()
{
    const auto memInfo = Files::readFile("/proc/meminfo");
    const auto total = readMemInfoBytes(memInfo, "MemTotal:");
    const auto available = readMemInfoBytes(memInfo, "MemAvailable:");

    auto usage = MemoryUsage {.processBytes = readResidentProcessBytes(),
                              .systemTotalBytes = total};

    if (total && available)
        usage.systemUsedBytes = *total - std::min(*available, *total);

    return usage;
}
} // namespace eacp::Platform
