#pragma once

#include "Containers.h"

#include <compare>
#include <cstdint>
#include <string>

namespace eacp::Time
{
// A duration in milliseconds. The framework's time currency: public APIs take
// this instead of std::chrono types so headers stay free of <chrono> (the
// same boundary FilePath draws around <filesystem>).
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

// Blocks the calling thread, keeping <thread> and <chrono> out of callers
// that just need to sleep.
void sleep(MS duration);

void sleepMS(int ms);

// Wall-clock time since the Unix epoch, for timestamps that leave the process.
MS sinceEpoch();

// UTC as ISO 8601 with milliseconds, "2026-10-27T18:48:02.569Z".
std::string formatIso8601(MS sinceUnixEpoch);

// A point in the future, for pump-until loops. Wraps the steady clock behind
// out-of-line methods so headers using it stay free of <chrono>.
class Deadline
{
public:
    explicit Deadline(MS timeout);

    bool expired() const;

    // Time left until the deadline, clamped to zero.
    MS remaining() const;

private:
    std::int64_t endNanoseconds = 0;
};

// Checks `condition` every `poll` until it holds or `timeout` passes, and
// returns whether it held. Sleeps the calling thread between checks and never
// pumps the event loop: for worker threads, child processes and waits on
// another process; Threads::runEventLoopUntil is the on-loop form.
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

// Steady-clock time since construction or the last restart(), in fractional
// milliseconds, for benchmarks and profiling logs.
class Stopwatch
{
public:
    Stopwatch();

    double elapsedMilliseconds() const;

    void restart();

private:
    std::int64_t startNanoseconds = 0;
};

// Repeated timings of one operation in milliseconds, for benchmarks that
// report a median or percentiles rather than a mean. An empty set reports 0.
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

// Runs `run` `warmups` times untimed, then `runs` times timed, and returns the
// mean milliseconds per timed run.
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
