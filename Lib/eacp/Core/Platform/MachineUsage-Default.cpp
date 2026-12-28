#include "MachineUsagePlatform.h"

namespace eacp::Platform
{
std::optional<Time::Nanoseconds> Detail::readProcessCpuTime()
{
    return {};
}

std::optional<Detail::SystemCpuTicks> Detail::readSystemCpuTicks()
{
    return {};
}

MemoryUsage getMemoryUsage()
{
    return {};
}
} // namespace eacp::Platform
