#include "../Common.h"
#include "ProcessChildModes.h"

#include <eacp/Core/Threads/Async.h>

using namespace nano;

namespace ProcessTimeLimitTests
{
namespace Proc = eacp::Processes;

constexpr auto shortLimit = eacp::Time::MS {1500};
constexpr auto generousLimit = eacp::Time::MS {60000};
constexpr auto childSleepSeconds = "20";
constexpr auto returnsWithinMilliseconds = 8000.0;

struct TimedRun
{
    Proc::ProcessResult result;
    double elapsedMilliseconds = 0.0;
};

TimedRun runTimed(const std::string& mode,
                  const std::string& parameter,
                  eacp::Time::MS limit,
                  bool captureOutput = true)
{
    auto options = ProcessChildModes::createChildOptions(mode, {parameter});
    options.timeLimit = limit;
    options.captureOutput = captureOutput;

    auto stopwatch = eacp::Time::Stopwatch {};
    auto result = Proc::run(std::move(options));
    return {std::move(result), stopwatch.elapsedMilliseconds()};
}

void checkStoppedAtTheLimit(const TimedRun& run)
{
    check(run.result.launched);
    check(run.result.timedOut);
    check(run.result.exited);
    check(run.result.exitCode != 0);
    check(run.elapsedMilliseconds >= (double) shortLimit.count - 1.0);
    check(run.elapsedMilliseconds < returnsWithinMilliseconds);
}

auto tStopsHungChild = test("Process/timeLimit/stopsAChildThatDoesNotExit") = []
{
    checkStoppedAtTheLimit(
        runTimed(ProcessChildModes::sleepSeconds, childSleepSeconds, shortLimit));
};

auto tStopsUncapturedChild =
    test("Process/timeLimit/stopsAChildWhoseOutputIsNotCaptured") = []
{
    checkStoppedAtTheLimit(runTimed(
        ProcessChildModes::sleepSeconds, childSleepSeconds, shortLimit, false));
};

auto tKeepsOutput = test("Process/timeLimit/keepsTheOutputWrittenBeforeIt") = []
{
    const auto run =
        runTimed(ProcessChildModes::sleepWhenReady, childSleepSeconds, shortLimit);

    checkStoppedAtTheLimit(run);
    check(run.result.output.starts_with(ProcessChildModes::readyLine));
};

auto tFastChild = test("Process/timeLimit/aFastChildGivesTheNormalResult") = []
{
    const auto failed =
        runTimed(ProcessChildModes::exitWith, "7", generousLimit).result;
    check(failed.exited);
    check(!failed.timedOut);
    check(failed.exitCode == 7);

    const auto wrote =
        runTimed(ProcessChildModes::writeBothStreams, "", generousLimit).result;
    check(!wrote.timedOut);
    check(wrote.exitCode == 0);
    check(wrote.output.starts_with("one"));
    check(eacp::Strings::contains(wrote.output, "three"));
    check(wrote.errorOutput.starts_with("two"));
};

auto tDescendantHoldsPipes =
    test("Process/timeLimit/returnsWhileADescendantHoldsThePipes") = []
{
    const auto run = runTimed(
        ProcessChildModes::sleepWithGrandchild, childSleepSeconds, shortLimit);

    checkStoppedAtTheLimit(run);
    check(!run.result.output.empty());
};

auto tOffByDefault = test("Process/timeLimit/offByDefault") = []
{
    const auto result = Proc::run(ProcessChildModes::createChildOptions(
        ProcessChildModes::sleepSeconds, {"1"}));

    check(result.exitCode == 0);
    check(!result.timedOut);
};

auto tWaitTwiceAfterTheLimit =
    test("Process/timeLimit/aSecondWaitReturnsTheSameCode") = []
{
    auto options = ProcessChildModes::createChildOptions(
        ProcessChildModes::sleepSeconds, {childSleepSeconds});
    options.timeLimit = shortLimit;

    auto process = Proc::Process {std::move(options)};
    check(!process.timedOut());

    const auto code = process.wait();
    check(process.timedOut());
    check(!process.isRunning());
    check(process.wait() == code);
};

auto tRunAsync = test("Process/timeLimit/appliesToRunAsync") = []
{
    auto options = ProcessChildModes::createChildOptions(
        ProcessChildModes::sleepSeconds, {childSleepSeconds});
    options.timeLimit = shortLimit;

    const auto result =
        Proc::runAsync(std::move(options)).waitFor(eacp::Time::MS {30000});
    check(result.launched);
    check(result.timedOut);
};
} // namespace ProcessTimeLimitTests
