#include "Time.h"

#include "Format.h"
#include "LoggingPlatform.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <thread>
#include <utility>

namespace eacp::Time
{
namespace
{
constexpr std::int64_t nanosecondsPerMs = 1'000'000;
constexpr auto latestNanoseconds = std::numeric_limits<std::int64_t>::max();
constexpr auto earliestNanoseconds = std::numeric_limits<std::int64_t>::min();
constexpr auto longestOffsetMs = latestNanoseconds / nanosecondsPerMs;
} // namespace

Instant Instant::now()
{
    const auto sinceEpoch = std::chrono::steady_clock::now().time_since_epoch();
    return Instant {
        std::chrono::duration_cast<std::chrono::nanoseconds>(sinceEpoch).count()};
}

Instant operator+(Instant instant, MS duration)
{
    if (duration.count > longestOffsetMs)
        return Instant {latestNanoseconds};

    if (duration.count < -longestOffsetMs)
        return Instant {earliestNanoseconds};

    const auto offset = duration.count * nanosecondsPerMs;

    if (offset > 0 && instant.nanoseconds > latestNanoseconds - offset)
        return Instant {latestNanoseconds};

    if (offset < 0 && instant.nanoseconds < earliestNanoseconds - offset)
        return Instant {earliestNanoseconds};

    return Instant {instant.nanoseconds + offset};
}

Instant operator-(Instant instant, MS duration)
{
    if (duration.count < -longestOffsetMs)
        return Instant {latestNanoseconds};

    return instant + MS {-duration.count};
}

void sleep(MS duration)
{
    std::this_thread::sleep_for(std::chrono::milliseconds {duration.count});
}

void sleepMS(int ms)
{
    sleep(MS {ms});
}

MS sinceEpoch()
{
    using namespace std::chrono;
    const auto now = system_clock::now().time_since_epoch();
    return MS {duration_cast<milliseconds>(now).count()};
}

std::string formatIso8601(MS sinceUnixEpoch)
{
    using namespace std::chrono;
    const auto time = sys_time<milliseconds> {milliseconds {sinceUnixEpoch.count}};
    const auto day = floor<days>(time);
    const auto date = year_month_day {day};
    const auto clock = hh_mm_ss {time - day};
    const auto year = static_cast<int>(date.year());
    const auto month = static_cast<unsigned>(date.month());
    const auto dayOfMonth = static_cast<unsigned>(date.day());
    return Strings::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}.{:03}Z",
                           year,
                           month,
                           dayOfMonth,
                           clock.hours().count(),
                           clock.minutes().count(),
                           clock.seconds().count(),
                           clock.subseconds().count());
}

std::string formatLocalTimeOfDay(MS sinceUnixEpoch)
{
    using namespace std::chrono;
    const auto time = sys_time<milliseconds> {milliseconds {sinceUnixEpoch.count}};
    const auto wholeSeconds = floor<seconds>(time);
    const auto millis = (time - wholeSeconds).count();
    const auto local = Detail::localTime(system_clock::to_time_t(wholeSeconds));
    return Strings::format("{:02}:{:02}:{:02}.{:03}",
                           local.tm_hour,
                           local.tm_min,
                           local.tm_sec,
                           millis);
}

Deadline::Deadline(MS timeout)
    : end(Instant::now() + timeout)
{
}

bool Deadline::expired() const
{
    return Instant::now() >= end;
}

MS Deadline::remaining() const
{
    const auto now = Instant::now();

    if (now >= end)
        return MS {0};

    const auto left = (end - now).count;
    return MS {(left + nanosecondsPerMs - 1) / nanosecondsPerMs};
}

Stopwatch::Stopwatch()
    : start(Instant::now())
{
}

double Stopwatch::elapsedMilliseconds() const
{
    return (Instant::now() - start).milliseconds();
}

void Stopwatch::restart()
{
    start = Instant::now();
}

ScopedTimer::ScopedTimer(double& totalToUse)
    : onElapsed([&totalToUse](double milliseconds) { totalToUse += milliseconds; })
{
}

ScopedTimer::ScopedTimer(ElapsedFunc onElapsedToUse)
    : onElapsed(std::move(onElapsedToUse))
{
}

ScopedTimer::~ScopedTimer()
{
    onElapsed(stopwatch.elapsedMilliseconds());
}

void Samples::add(double milliseconds)
{
    values.add(milliseconds);
}

int Samples::size() const
{
    return values.size();
}

bool Samples::isEmpty() const
{
    return values.empty();
}

double Samples::median() const
{
    return percentile(0.5);
}

double Samples::percentile(double fraction) const
{
    if (isEmpty())
        return 0.0;

    auto ordered = sorted();
    auto rank = std::clamp(fraction, 0.0, 1.0) * (double) (ordered.size() - 1);
    auto below = (int) rank;
    auto above = std::min(below + 1, ordered.size() - 1);

    return std::lerp(ordered[below], ordered[above], rank - (double) below);
}

double Samples::minimum() const
{
    return percentile(0.0);
}

double Samples::maximum() const
{
    return percentile(1.0);
}

std::string Samples::describe() const
{
    if (isEmpty())
        return "none";

    return Strings::format("{} samples, median {:.1f} ms, p95 {:.1f} ms, "
                           "max {:.1f} ms",
                           size(),
                           median(),
                           percentile(0.95),
                           maximum());
}

Vector<double> Samples::sorted() const
{
    auto copy = values;
    copy.sort();
    return copy;
}
} // namespace eacp::Time
