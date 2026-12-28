#include "MachineUsagePlatform.h"

#include "../Threads/Mutex.h"
#include "../Utils/Containers.h"
#include "../Utils/Singleton.h"

#include <mach/mach.h>
#include <sys/sysctl.h>

namespace eacp::Platform
{
namespace
{
class MachHostPort
{
public:
    MachHostPort() = default;
    ~MachHostPort() { mach_port_deallocate(mach_task_self(), port); }

    MachHostPort(const MachHostPort&) = delete;
    MachHostPort& operator=(const MachHostPort&) = delete;

    host_t get() const { return port; }

private:
    host_t port = mach_host_self();
};

std::optional<std::uint64_t> readPhysicalMemoryBytes()
{
    auto bytes = std::uint64_t {0};
    auto size = sizeof(bytes);

    if (sysctlbyname("hw.memsize", &bytes, &size, nullptr, 0) != 0)
        return {};

    return bytes;
}

std::optional<std::uint64_t> readProcessFootprintBytes()
{
    auto info = task_vm_info_data_t {};
    auto count = mach_msg_type_number_t {TASK_VM_INFO_COUNT};
    auto* infoOut = reinterpret_cast<task_info_t>(&info);

    if (task_info(mach_task_self(), TASK_VM_INFO, infoOut, &count) != KERN_SUCCESS)
        return {};

    return info.phys_footprint;
}

// The counters are read one at a time, so purgeable pages can briefly
// outnumber the anonymous ones they are part of.
std::uint64_t subtractOrZero(std::uint64_t from, std::uint64_t amount)
{
    if (amount > from)
        return 0;

    return from - amount;
}

// Activity Monitor's "Memory Used": app memory (anonymous pages less the
// purgeable ones), wired and compressed.
std::optional<std::uint64_t> readUsedMemoryBytes()
{
    const auto host = MachHostPort {};
    auto statistics = vm_statistics64_data_t {};
    auto count = mach_msg_type_number_t {HOST_VM_INFO64_COUNT};
    auto* statisticsOut = reinterpret_cast<host_info64_t>(&statistics);

    if (host_statistics64(host.get(), HOST_VM_INFO64, statisticsOut, &count)
        != KERN_SUCCESS)
    {
        return {};
    }

    const auto appPages =
        subtractOrZero(statistics.internal_page_count, statistics.purgeable_count);
    const auto usedPages =
        appPages + statistics.wire_count + statistics.compressor_page_count;

    return usedPages * vm_page_size;
}

std::optional<host_cpu_load_info_data_t> readWrappingCpuTicks()
{
    const auto host = MachHostPort {};
    auto load = host_cpu_load_info_data_t {};
    auto count = mach_msg_type_number_t {HOST_CPU_LOAD_INFO_COUNT};
    auto* loadOut = reinterpret_cast<host_info_t>(&load);

    if (host_statistics(host.get(), HOST_CPU_LOAD_INFO, loadOut, &count)
        != KERN_SUCCESS)
    {
        return {};
    }

    return load;
}

using WidenedCpuTicks = Array<std::uint64_t, CPU_STATE_MAX>;

// The kernel's counters are 32-bit and summed over every core, so they wrap
// within weeks on a many-core Mac.
class CpuTickWidener
{
public:
    std::optional<WidenedCpuTicks> read()
    {
        // Held across the kernel's read too: an older reading applied after a
        // newer one would count as a whole wrap.
        const auto lock = Threads::ScopedLock {mutex};
        const auto current = readWrappingCpuTicks();

        if (!current)
            return {};

        for (auto state = 0; state < CPU_STATE_MAX; ++state)
        {
            widened[state] =
                Detail::advanceWrappingCounter(widened[state],
                                               previous.cpu_ticks[state],
                                               current->cpu_ticks[state]);
        }

        previous = *current;
        return widened;
    }

private:
    Threads::Mutex mutex;
    host_cpu_load_info_data_t previous {};
    WidenedCpuTicks widened {};
};
} // namespace

std::optional<Detail::SystemCpuTicks> Detail::readSystemCpuTicks()
{
    const auto ticks = Singleton::get<CpuTickWidener>().read();

    if (!ticks)
        return {};

    const auto busy = ticks->get(CPU_STATE_USER) + ticks->get(CPU_STATE_SYSTEM)
                      + ticks->get(CPU_STATE_NICE);

    return SystemCpuTicks {.busy = busy, .total = busy + ticks->get(CPU_STATE_IDLE)};
}

MemoryUsage getMemoryUsage()
{
    return {.processBytes = readProcessFootprintBytes(),
            .systemUsedBytes = readUsedMemoryBytes(),
            .systemTotalBytes = readPhysicalMemoryBytes()};
}
} // namespace eacp::Platform
