#include "PreciseSleeper.h"

#include <chrono>
#include <thread>

namespace ComputeBackendsDemo
{
struct PreciseSleeper::Native
{
};

PreciseSleeper::PreciseSleeper() = default;

void PreciseSleeper::waitUntil(Time::Instant wakeTime)
{
    using Clock = std::chrono::steady_clock;
    auto sinceEpoch = std::chrono::nanoseconds {wakeTime.nanoseconds};

    std::this_thread::sleep_until(
        Clock::time_point {std::chrono::duration_cast<Clock::duration>(sinceEpoch)});
}
} // namespace ComputeBackendsDemo
