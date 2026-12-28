#include "MachineUsagePlatform.h"

#include <algorithm>

namespace eacp::Platform
{
namespace
{
Detail::CpuTimes readCpuTimes()
{
    return {.readAt = Time::Instant::now(),
            .process = Detail::readProcessCpuTime(),
            .system = Detail::readSystemCpuTicks()};
}

std::optional<double> calculateProcessCores(const Detail::CpuTimes& earlier,
                                            const Detail::CpuTimes& later)
{
    if (!earlier.process || !later.process || later.readAt <= earlier.readAt)
        return {};

    const auto cpuNanoseconds = later.process->count - earlier.process->count;
    const auto elapsed = later.readAt - earlier.readAt;

    return static_cast<double>(cpuNanoseconds) / static_cast<double>(elapsed.count);
}

std::optional<double>
    calculateSystemFraction(const std::optional<Detail::SystemCpuTicks>& earlier,
                            const std::optional<Detail::SystemCpuTicks>& later)
{
    if (!earlier || !later || later->total <= earlier->total)
        return {};

    const auto busyTicks =
        static_cast<double>(later->busy) - static_cast<double>(earlier->busy);
    const auto totalTicks = static_cast<double>(later->total - earlier->total);

    return std::clamp(busyTicks / totalTicks, 0.0, 1.0);
}
} // namespace

CpuLoad Detail::calculateCpuLoad(const CpuTimes& earlier, const CpuTimes& later)
{
    return {.processCores = calculateProcessCores(earlier, later),
            .systemFraction = calculateSystemFraction(earlier.system, later.system)};
}

Detail::CpuTimes Detail::nextStartingTimes(const CpuTimes& previous,
                                           const CpuTimes& current)
{
    auto next = previous;

    if (current.process && current.readAt > previous.readAt)
    {
        next.readAt = current.readAt;
        next.process = current.process;
    }

    if (current.system)
        next.system = current.system;

    return next;
}

std::uint64_t Detail::advanceWrappingCounter(std::uint64_t widened,
                                             std::uint32_t previous,
                                             std::uint32_t current)
{
    const auto movedBy = static_cast<std::uint32_t>(current - previous);
    return widened + movedBy;
}

struct CpuLoadMeter::Impl
{
    Detail::CpuTimes previous = readCpuTimes();
};

CpuLoadMeter::CpuLoadMeter() = default;

CpuLoad CpuLoadMeter::measureSinceLastCall()
{
    const auto current = readCpuTimes();
    const auto load = Detail::calculateCpuLoad(impl->previous, current);
    impl->previous = Detail::nextStartingTimes(impl->previous, current);
    return load;
}

} // namespace eacp::Platform
