#include "Common.h"

#include <eacp/Core/Platform/MachineUsagePlatform.h>

using namespace nano;

namespace MachineUsageTests
{
using namespace eacp;
using namespace eacp::Platform::Detail;
using eacp::Platform::CpuLoadMeter;
using eacp::Platform::getMemoryUsage;

constexpr auto megabyte = std::size_t {1024 * 1024};
constexpr auto oneSecond = std::int64_t {1'000'000'000};
constexpr auto burnedCpuTime = Time::Nanoseconds {oneSecond / 2};

Time::Nanoseconds processCpuTime()
{
    return readProcessCpuTime().value_or(Time::Nanoseconds {});
}

void burnProcessCpuTime()
{
    constexpr auto giveUpAfter = Time::MS {20'000};

    const auto start = processCpuTime();
    const auto deadline = Time::Deadline {giveUpAfter};

    while (processCpuTime().count - start.count < burnedCpuTime.count
           && !deadline.expired())
    {
    }
}

auto tWrappingCounterKeepsCounting =
    test("MachineUsage/aWrappedTickCounterStillCountsForward") = []
{
    constexpr auto widenedSoFar = std::uint64_t {1'000'000};
    constexpr auto beforeWrap = std::uint32_t {0xFFFF'FFF0};
    constexpr auto afterWrap = std::uint32_t {0x10};
    constexpr auto ticksAcrossTheWrap = std::uint64_t {0x20};

    check(advanceWrappingCounter(widenedSoFar, beforeWrap, afterWrap)
          == widenedSoFar + ticksAcrossTheWrap);
    check(advanceWrappingCounter(widenedSoFar, afterWrap, afterWrap)
          == widenedSoFar);
};

auto tCalculatesCoresAndFraction =
    test("MachineUsage/loadIsCpuTimeOverWallTimeAndBusyOverTotal") = []
{
    const auto earlier =
        CpuTimes {.process = Time::Nanoseconds {}, .system = SystemCpuTicks {}};
    const auto later = CpuTimes {.readAt = {2 * oneSecond},
                                 .process = Time::Nanoseconds {5 * oneSecond},
                                 .system = SystemCpuTicks {.busy = 3, .total = 4}};

    const auto load = calculateCpuLoad(earlier, later);

    check(load.processCores == 2.5);
    check(load.systemFraction == 0.75);
};

auto tIdleIsZeroNotEmpty = test("MachineUsage/anIdleSpanReadsAsZeroNotEmpty") = []
{
    const auto earlier =
        CpuTimes {.process = Time::Nanoseconds {}, .system = SystemCpuTicks {}};
    const auto later = CpuTimes {.readAt = {oneSecond},
                                 .process = Time::Nanoseconds {},
                                 .system = SystemCpuTicks {.busy = 0, .total = 4}};

    const auto load = calculateCpuLoad(earlier, later);

    check(load.processCores == 0.0);
    check(load.systemFraction == 0.0);
};

auto tNoTimeIsEmpty = test("MachineUsage/noElapsedTimeReadsAsEmpty") = []
{
    const auto reading = CpuTimes {.readAt = {7},
                                   .process = Time::Nanoseconds {7},
                                   .system = SystemCpuTicks {.busy = 1, .total = 2}};

    const auto load = calculateCpuLoad(reading, reading);

    check(!load.processCores);
    check(!load.systemFraction);
};

auto tTicksGoingBackIsEmpty =
    test("MachineUsage/aSystemTotalThatWentBackReadsAsEmpty") = []
{
    const auto earlier = CpuTimes {.system = SystemCpuTicks {.busy = 2, .total = 8}};
    const auto later = CpuTimes {.system = SystemCpuTicks {.busy = 3, .total = 7}};

    check(!calculateCpuLoad(earlier, later).systemFraction);
};

auto tMissingReadingIsEmpty =
    test("MachineUsage/aMissingReadingLeavesItsFigureEmpty") = []
{
    const auto complete =
        CpuTimes {.process = Time::Nanoseconds {}, .system = SystemCpuTicks {}};
    const auto missing = CpuTimes {.readAt = {1}};
    const auto completeAgain =
        CpuTimes {.readAt = {2},
                  .process = Time::Nanoseconds {1},
                  .system = SystemCpuTicks {.busy = 1, .total = 1}};

    const auto intoMissing = calculateCpuLoad(complete, missing);
    const auto outOfMissing = calculateCpuLoad(missing, completeAgain);

    check(!intoMissing.processCores);
    check(!intoMissing.systemFraction);
    check(!outOfMissing.processCores);
    check(!outOfMissing.systemFraction);
};

auto tFailedReadingKeepsTheStart =
    test("MachineUsage/afterAFailedReadingTheLoadSpansBackToTheLastGoodOne") = []
{
    const auto first =
        CpuTimes {.process = Time::Nanoseconds {}, .system = SystemCpuTicks {}};
    const auto failed = CpuTimes {.readAt = {oneSecond}};
    const auto last = CpuTimes {.readAt = {2 * oneSecond},
                                .process = Time::Nanoseconds {oneSecond},
                                .system = SystemCpuTicks {.busy = 1, .total = 4}};

    const auto load = calculateCpuLoad(nextStartingTimes(first, failed), last);

    check(load.processCores == 0.5);
    check(load.systemFraction == 0.25);
};

auto tNoTimeKeepsTheStart =
    test("MachineUsage/cpuTimeReadWithNoTimeElapsedCountsInTheNextLoad") = []
{
    const auto first = CpuTimes {.process = Time::Nanoseconds {}};
    const auto sameInstant = CpuTimes {.process = Time::Nanoseconds {oneSecond}};
    const auto last =
        CpuTimes {.readAt = {oneSecond}, .process = Time::Nanoseconds {oneSecond}};

    const auto load = calculateCpuLoad(nextStartingTimes(first, sameInstant), last);

    check(load.processCores == 1.0);
};

auto tRecoversFromAFailedStart =
    test("MachineUsage/aMeterWhoseFirstReadingFailedStartsFromTheNext") = []
{
    const auto reading = CpuTimes {.readAt = {oneSecond},
                                   .process = Time::Nanoseconds {oneSecond},
                                   .system = SystemCpuTicks {.busy = 1, .total = 2}};

    const auto next = nextStartingTimes(CpuTimes {}, reading);

    check(next.readAt == reading.readAt);
    check(next.process == reading.process);
    check(next.system.has_value());
};

// The thread burns a fixed amount of CPU time however long a loaded machine
// takes to give it, and is held to that time over the wall time seen here.
auto tBusyThreadIsCounted =
    test("MachineUsage/aBusyThreadReadsAsItsCpuTimeOverTheWallTime") = []
{
    if (!Platform::hasThreads() || Platform::isWeb())
        return;

    constexpr auto mostCoresOneThreadCanRead = 1.5;

    const auto start = Time::Instant::now();
    auto meter = CpuLoadMeter {};

    auto burner = Threads::Thread {burnProcessCpuTime};
    burner.join();

    const auto load = meter.measureSinceLastCall();
    const auto elapsed = Time::Instant::now() - start;
    const auto fewestCores = burnedCpuTime.seconds() / elapsed.seconds();
    const auto cores = load.processCores.value_or(0.0);
    LOG("one busy thread read as ", cores, " cores, at least ", fewestCores);

    check(cores >= fewestCores);
    check(cores < mostCoresOneThreadCanRead);
};

auto tSystemFractionIsAFraction =
    test("MachineUsage/theSystemFractionIsBetweenZeroAndOne") = []
{
    constexpr auto severalSchedulerTicks = Time::MS {200};
    constexpr auto longestWait = Time::MS {10'000};
    constexpr auto reportsAFraction = !Platform::isAndroid() && !Platform::isWeb();

    auto meter = CpuLoadMeter {};
    const auto deadline = Time::Deadline {longestWait};
    auto fraction = std::optional<double> {};

    // Every program on a Mac shares one allowance of fresh system readings.
    do
    {
        Time::sleep(severalSchedulerTicks);
        fraction = meter.measureSinceLastCall().systemFraction;
    } while (reportsAFraction && !fraction && !deadline.expired());

    if constexpr (reportsAFraction)
        check(fraction.has_value());

    if (fraction)
        check(*fraction >= 0.0 && *fraction <= 1.0);
};

auto tFirstCallIsSane =
    test("MachineUsage/theFirstCallMeasuresFromConstruction") = []
{
    constexpr auto longEnoughToMeasure = Time::MS {20};

    auto meter = CpuLoadMeter {};
    Time::sleep(longEnoughToMeasure);

    const auto cores = meter.measureSinceLastCall().processCores;

    check(cores.has_value() == !Platform::isWeb());
    check(cores.value_or(0.0) >= 0.0);
};

auto tConcurrentReadersNeverJump =
    test("MachineUsage/concurrentReadersNeverSeeTheTicksJump") = []
{
    if (!Platform::hasThreads())
        return;

    constexpr auto readers = 4;
    constexpr auto readsEach = 2000;
    constexpr auto halfAWrap = std::uint64_t {1} << 31;

    const auto before = readSystemCpuTicks();

    {
        auto threads = Vector<Threads::Thread> {};

        for (auto reader = 0; reader < readers; ++reader)
        {
            threads.create(
                []
                {
                    for (auto read = 0; read < readsEach; ++read)
                        readSystemCpuTicks();
                });
        }
    }

    const auto after = readSystemCpuTicks();

    if (before && after)
        check(after->total < before->total + halfAWrap);
};

auto tSystemMemoryIsSane = test("MachineUsage/systemMemoryIsUsedWithinTotal") = []
{
    if (Platform::isWeb())
        return;

    const auto usage = getMemoryUsage();
    const auto process = usage.processBytes.value_or(0);
    const auto used = usage.systemUsedBytes.value_or(0);
    const auto total = usage.systemTotalBytes.value_or(0);

    check(process > 0);
    check(process < total);
    check(used > 0);
    check(used <= total);
};

auto tWebReportsNothing = test("MachineUsage/theWebLeavesEveryFigureEmpty") = []
{
    if (!Platform::isWeb())
        return;

    const auto memory = getMemoryUsage();
    const auto load = CpuLoadMeter {}.measureSinceLastCall();

    check(!memory.processBytes);
    check(!memory.systemUsedBytes);
    check(!memory.systemTotalBytes);
    check(!load.processCores);
    check(!load.systemFraction);
};

// GCC removes a heap block nothing outside the test can see, along with the
// writes that fill it; storing its address in a volatile pointer keeps both.
std::uint8_t* volatile escapedBlock = nullptr;

void makeBlockVisibleOutsideTheTest(Vector<std::uint8_t>& block)
{
    escapedBlock = block.data();
}

auto tTouchedBlockIsCounted =
    test("MachineUsage/touchingABlockRaisesTheProcessBytesByItsSize") = []
{
    if (Platform::isWeb())
        return;

    constexpr auto blockBytes = 128 * megabyte;
    constexpr auto smallestCountedShare = 0.75;
    constexpr auto filler = std::uint8_t {1};

    const auto before = getMemoryUsage().processBytes.value_or(0);

    auto block = Vector<std::uint8_t> {};
    block.resize(blockBytes, filler);
    makeBlockVisibleOutsideTheTest(block);

    const auto after = getMemoryUsage().processBytes.value_or(0);
    const auto rise = static_cast<double>(after) - static_cast<double>(before);
    LOG("touching ",
        blockBytes / megabyte,
        " MiB raised the process by ",
        rise / static_cast<double>(megabyte),
        " MiB");

    check(rise > smallestCountedShare * static_cast<double>(blockBytes));
    check(block.back() == filler);
};
} // namespace MachineUsageTests
