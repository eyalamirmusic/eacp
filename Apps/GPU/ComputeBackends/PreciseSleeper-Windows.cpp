#include "PreciseSleeper.h"

#include <eacp/Core/Threads/ThreadUtils.h>
#include <eacp/Core/Utils/UniqueHandle-Windows.h>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace ComputeBackendsDemo
{
struct PreciseSleeper::Native
{
    void sleepFor(Time::Nanoseconds duration) const
    {
        constexpr auto nanosecondsPerTimerUnit = 100;
        auto due = LARGE_INTEGER {};
        due.QuadPart = -duration.count / nanosecondsPerTimerUnit;

        if (due.QuadPart < 0 && timer
            && SetWaitableTimer(timer.get(), &due, 0, nullptr, nullptr, FALSE))
            WaitForSingleObject(timer.get(), INFINITE);
    }

    Windows::UniqueHandle timer {CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS)};
};

PreciseSleeper::PreciseSleeper() = default;

void PreciseSleeper::waitUntil(Time::Instant wakeTime)
{
    constexpr auto spinTime = Time::Nanoseconds {300'000};

    auto remaining = wakeTime - Time::Instant::now();
    impl->sleepFor({remaining.count - spinTime.count});

    while (Time::Instant::now() < wakeTime)
        Threads::spinPause();
}
} // namespace ComputeBackendsDemo
