#include "Common.h"

#include <eacp/Core/Utils/Time.h>

#include <chrono>
#include <cstdint>
#include <limits>

using namespace nano;
using eacp::Time::formatIso8601;
using eacp::Time::Instant;
using eacp::Time::MS;
using eacp::Time::Nanoseconds;

namespace
{
constexpr auto unixEpoch = MS {0};
constexpr auto selfDestructCrash = MS {1793126882569};
constexpr auto leapDayPlusOneMillisecond = MS {951782400001};
} // namespace

auto tFormatsIso8601 = test("Time/formatIso8601") = []
{
    check(formatIso8601(unixEpoch) == "1970-01-01T00:00:00.000Z");
    check(formatIso8601(selfDestructCrash) == "2026-10-27T18:48:02.569Z");
    check(formatIso8601(leapDayPlusOneMillisecond) == "2000-02-29T00:00:00.001Z");
};

auto tFormatsLocalTimeOfDay = test("Time/formatLocalTimeOfDay") = []
{
    const auto text = eacp::Time::formatLocalTimeOfDay(selfDestructCrash);

    check(text.size() == 12);
    check(text[2] == ':' && text[5] == ':' && text[8] == '.');
    check(text.ends_with(":02.569"));

    for (auto index: {0, 1, 3, 4, 6, 7, 9, 10, 11})
        check(text[(size_t) index] >= '0' && text[(size_t) index] <= '9');

    check(eacp::Time::formatLocalTimeOfDay(MS {1793126882005}).ends_with(".005"));
};

auto tSinceEpochIsWallClock = test("Time/sinceEpochIsWallClock") = []
{ check(eacp::Time::sinceEpoch() > selfDestructCrash); };

auto tInstantMatchesSteadyClock = test("Time/instantMatchesSteadyClock") = []
{
    using namespace std::chrono;
    const auto before = Instant::now();
    const auto chronoNow =
        duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
    const auto after = Instant::now();

    check(before.nanoseconds <= chronoNow);
    check(chronoNow <= after.nanoseconds);
};

auto tInstantAdvances = test("Time/instantAdvancesAcrossASleep") = []
{
    const auto start = Instant::now();
    eacp::Time::sleep(MS {20});
    const auto elapsed = Instant::now() - start;

    check(elapsed.milliseconds() >= 20.0);
    check(elapsed.seconds() >= 0.02);
    check(Instant::now() > start);
};

auto tInstantArithmetic = test("Time/instantArithmetic") = []
{
    const auto origin = Instant {5'000'000'000};

    check(origin + MS {3} == Instant {5'003'000'000});
    check(origin - MS {3} == Instant {4'997'000'000});
    check((origin + MS {1500}) - origin == Nanoseconds {1'500'000'000});
    check((origin - (origin + MS {2})).count == -2'000'000);
    check(origin - MS {-3} == origin + MS {3});
    check(Instant {} < origin);
    check(Instant {} == Instant {});
    check(origin.secondsSinceClockEpoch() == 5.0);
};

auto tInstantSaturates = test("Time/instantSaturates") = []
{
    const auto latest = std::numeric_limits<std::int64_t>::max();
    const auto earliest = std::numeric_limits<std::int64_t>::min();

    check(Instant::now() + MS {latest} == Instant {latest});
    check(Instant {latest - 1} + MS {1} == Instant {latest});
    check(Instant::now() - MS {latest} == Instant {earliest});
    check(Instant {} - MS {earliest} == Instant {latest});
};

auto tStopwatchMeasuresASleep = test("Time/stopwatchMeasuresASleep") = []
{
    auto stopwatch = eacp::Time::Stopwatch {};
    eacp::Time::sleep(MS {20});
    check(stopwatch.elapsedMilliseconds() >= 20.0);
};

auto tStopwatchRestartsFromNow = test("Time/stopwatchRestartsFromNow") = []
{
    auto stopwatch = eacp::Time::Stopwatch {};
    eacp::Time::sleep(MS {20});
    const auto beforeRestart = stopwatch.elapsedMilliseconds();
    stopwatch.restart();
    check(stopwatch.elapsedMilliseconds() < beforeRestart);
};

auto tScopedTimerAccumulates = test("Time/scopedTimerAccumulates") = []
{
    auto total = 0.0;

    {
        auto timer = eacp::Time::ScopedTimer {total};
        eacp::Time::sleep(MS {5});
        check(total == 0.0);
    }

    const auto afterFirst = total;
    check(afterFirst >= 5.0);

    {
        auto timer = eacp::Time::ScopedTimer {total};
        eacp::Time::sleep(MS {5});
    }

    check(total >= afterFirst + 5.0);
};

auto tScopedTimerCallsBackOnce = test("Time/scopedTimerCallsBackOnce") = []
{
    auto calls = 0;
    auto elapsed = -1.0;

    {
        auto timer = eacp::Time::ScopedTimer {[&](double milliseconds)
                                              {
                                                  ++calls;
                                                  elapsed = milliseconds;
                                              }};
        check(calls == 0);
    }

    check(calls == 1);
    check(elapsed >= 0.0);
};

namespace
{
eacp::Time::Samples samplesOf(std::initializer_list<double> values)
{
    auto samples = eacp::Time::Samples {};

    for (auto value: values)
        samples.add(value);

    return samples;
}
} // namespace

auto tSamplesEmptyReportZero = test("Time/samplesEmptyReportZero") = []
{
    auto samples = eacp::Time::Samples {};
    check(samples.isEmpty());
    check(samples.size() == 0);
    check(samples.median() == 0.0);
    check(samples.percentile(0.95) == 0.0);
    check(samples.minimum() == 0.0);
    check(samples.maximum() == 0.0);
    check(samples.describe() == "none");
};

auto tSamplesOrderStatistics = test("Time/samplesOrderStatistics") = []
{
    auto samples = samplesOf({5.0, 1.0, 4.0, 2.0, 3.0});
    check(samples.size() == 5);
    check(samples.median() == 3.0);
    check(samples.minimum() == 1.0);
    check(samples.maximum() == 5.0);
    check(samples.percentile(0.25) == 2.0);
    check(samples.percentile(-1.0) == 1.0);
    check(samples.percentile(2.0) == 5.0);
};

auto tSamplesInterpolate = test("Time/samplesInterpolate") = []
{
    auto samples = samplesOf({4.0, 1.0, 3.0, 2.0});
    check(samples.median() == 2.5);
    check(samplesOf({1.0, 2.0, 3.0, 4.0, 5.0}).percentile(0.125) == 1.5);
    check(samplesOf({7.0}).percentile(0.95) == 7.0);
};

auto tSamplesDescribe = test("Time/samplesDescribe") = []
{
    auto samples = eacp::Time::Samples {};

    for (auto i = 0; i <= 100; ++i)
        samples.add((double) i);

    check(samples.describe()
          == "101 samples, median 50.0 ms, p95 95.0 ms, max 100.0 ms");
};

auto tMillisecondsPerRunCountsRuns = test("Time/millisecondsPerRunCountsRuns") = []
{
    auto calls = 0;
    auto perRun = eacp::Time::millisecondsPerRun(2, 3, [&] { ++calls; });
    check(calls == 5);
    check(perRun >= 0.0);
    check(eacp::Time::millisecondsPerRun(1, 0, [&] { ++calls; }) == 0.0);
    check(calls == 6);
};

auto tMillisecondsPerRunAverages = test("Time/millisecondsPerRunAverages") = []
{
    auto perRun =
        eacp::Time::millisecondsPerRun(0, 2, [] { eacp::Time::sleep(MS {10}); });
    check(perRun >= 10.0);
};

auto tWaitUntilReturnsOnceTheConditionHolds =
    test("Time/waitUntilReturnsOnceTheConditionHolds") = []
{
    auto checks = 0;
    auto stopwatch = eacp::Time::Stopwatch {};

    check(eacp::Time::waitUntil([&] { return ++checks == 3; }, MS {10000}, MS {1}));
    check(checks == 3);
    check(stopwatch.elapsedMilliseconds() < 5000.0);
};

auto tWaitUntilChecksOnceWhenAlreadyTrue =
    test("Time/waitUntilChecksOnceWhenAlreadyTrue") = []
{
    auto checks = 0;

    check(eacp::Time::waitUntil([&] { return ++checks > 0; }, MS {0}));
    check(checks == 1);
};

auto tWaitUntilGivesUpAtTheTimeout = test("Time/waitUntilGivesUpAtTheTimeout") = []
{
    auto stopwatch = eacp::Time::Stopwatch {};

    check(!eacp::Time::waitUntil([] { return false; }, MS {30}, MS {5}));
    check(stopwatch.elapsedMilliseconds() >= 30.0);
};
