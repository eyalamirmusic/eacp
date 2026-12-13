#include "Time.h"

#include "Format.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

namespace eacp::Time
{
namespace
{
constexpr std::int64_t nanosecondsPerMs = 1'000'000;

std::int64_t nowNanoseconds()
{
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch())
        .count();
}
} // namespace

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

// Kept in nanoseconds: a whole-millisecond start would let the deadline pass up
// to a millisecond before the full timeout has.
Deadline::Deadline(MS timeout)
    : endNanoseconds(nowNanoseconds() + timeout.count * nanosecondsPerMs)
{
}

bool Deadline::expired() const
{
    return nowNanoseconds() >= endNanoseconds;
}

MS Deadline::remaining() const
{
    const auto left = endNanoseconds - nowNanoseconds();

    if (left <= 0)
        return MS {0};

    return MS {(left + nanosecondsPerMs - 1) / nanosecondsPerMs};
}

Stopwatch::Stopwatch()
    : startNanoseconds(nowNanoseconds())
{
}

double Stopwatch::elapsedMilliseconds() const
{
    return (double) (nowNanoseconds() - startNanoseconds) / 1e6;
}

void Stopwatch::restart()
{
    startNanoseconds = nowNanoseconds();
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
