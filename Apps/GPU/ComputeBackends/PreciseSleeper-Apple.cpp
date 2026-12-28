#include "PreciseSleeper.h"

#include <mach/mach_time.h>

namespace ComputeBackendsDemo
{
struct PreciseSleeper::Native
{
    Native() { mach_timebase_info(&timebase); }

    std::uint64_t ticksIn(Time::Nanoseconds duration) const
    {
        return (std::uint64_t) duration.count * timebase.denom / timebase.numer;
    }

    mach_timebase_info_data_t timebase {};
};

PreciseSleeper::PreciseSleeper() = default;

void PreciseSleeper::waitUntil(Time::Instant wakeTime)
{
    while (true)
    {
        auto ticks = mach_absolute_time();
        auto remaining = wakeTime - Time::Instant::now();

        if (remaining.count <= 0)
            return;

        mach_wait_until(ticks + impl->ticksIn(remaining));
    }
}
} // namespace ComputeBackendsDemo
