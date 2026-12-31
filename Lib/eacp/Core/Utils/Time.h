#pragma once

#include "Containers.h"
#include "Instant.h"

#include <compare>
#include <cstdint>
#include <functional>
#include <string>

namespace eacp::Time
{
struct MS
{
    std::int64_t count = 0;

    friend constexpr auto operator<=>(MS, MS) = default;
};

constexpr MS operator+(MS first, MS second)
{
    return MS {first.count + second.count};
}

constexpr MS operator*(MS duration, std::int64_t factor)
{
    return MS {duration.count * factor};
}

struct Nanoseconds
{
    std::int64_t count = 0;

    constexpr double milliseconds() const { return (double) count / 1e6; }
    constexpr double seconds() const { return (double) count / 1e9; }

    friend constexpr auto operator<=>(Nanoseconds, Nanoseconds) = default;
};

// Saturates at the int64 range instead of overflowing.
Instant operator+(Instant instant, MS duration);
Instant operator-(Instant instant, MS duration);

constexpr Nanoseconds operator-(Instant later, Instant earlier)
{
    return Nanoseconds {later.nanoseconds - earlier.nanoseconds};
}

void sleep(MS duration);

void sleepMS(int ms);

// Wall-clock time since the Unix epoch.
MS sinceEpoch();

// UTC as ISO 8601 with milliseconds, "2026-10-27T18:48:02.569Z".
std::string formatIso8601(MS sinceUnixEpoch);

// Local time of day with milliseconds, "18:48:02.569".
std::string formatLocalTimeOfDay(MS sinceUnixEpoch);

class Deadline
{
public:
    explicit Deadline(MS timeout);

    bool expired() const;

    // Time left until the deadline, clamped to zero.
    MS remaining() const;

private:
    Instant end;
};

// Sleeps the calling thread between checks and never pumps the event loop;
// Threads::runEventLoopUntil is the on-loop form.
template <typename Condition>
bool waitUntil(Condition&& condition, MS timeout, MS poll = MS {10})
{
    auto deadline = Deadline {timeout};

    while (!condition())
    {
        if (deadline.expired())
            return false;

        sleep(poll);
    }

    return true;
}

// Steady-clock milliseconds since construction or the last restart().
class Stopwatch
{
public:
    Stopwatch();

    double elapsedMilliseconds() const;

    void restart();

private:
    Instant start;
};

// Delivers its scope's milliseconds on destruction; a total must outlive it.
class ScopedTimer
{
public:
    using ElapsedFunc = std::function<void(double milliseconds)>;

    explicit ScopedTimer(double& totalToUse);
    explicit ScopedTimer(ElapsedFunc onElapsedToUse);
    ~ScopedTimer();

    ScopedTimer(const ScopedTimer&) = delete;
    ScopedTimer& operator=(const ScopedTimer&) = delete;

private:
    ElapsedFunc onElapsed = [](double) {};
    Stopwatch stopwatch;
};

// Timings in milliseconds; an empty set reports 0.
class Samples
{
public:
    void add(double milliseconds);

    int size() const;
    bool isEmpty() const;

    double median() const;

    // Linearly interpolated between the two nearest samples; 0 is the
    // minimum, 0.5 the median and 1 the maximum.
    double percentile(double fraction) const;

    double minimum() const;
    double maximum() const;

    // "40 samples, median 1.2 ms, p95 3.4 ms, max 5.6 ms", or "none".
    std::string describe() const;

private:
    Vector<double> sorted() const;

    Vector<double> values;
};

// Mean milliseconds per timed run, after warmups untimed runs.
template <typename Callable>
double millisecondsPerRun(int warmups, int runs, Callable&& run)
{
    for (auto i = 0; i < warmups; ++i)
        run();

    auto stopwatch = Stopwatch {};

    for (auto i = 0; i < runs; ++i)
        run();

    return runs > 0 ? stopwatch.elapsedMilliseconds() / (double) runs : 0.0;
}
} // namespace eacp::Time
