#include "Common.h"
#include "HarnessScript.h"

#include <optional>

using namespace nano;

namespace ProcessDescendantsTests
{
namespace Proc = eacp::Processes;

constexpr auto exitWait = eacp::Time::MS {5000};
constexpr auto descendantsEndWithinMilliseconds = 2000.0;

bool waitUntilExited(const Proc::Process& process)
{
    return eacp::Time::waitUntil([&] { return !process.isRunning(); }, exitWait);
}

// The child starts a sleeper that shares its stdout and exits at once, so only
// the sleeper keeps the captured output open when the Process is destroyed.
auto tDestroyAfterExit =
    test("ProcessDescendants/destroyingAfterTheChildExitedEndsWhatItStarted") = []
{
    auto options = HarnessScript {}.spawnSleeping(10000).print("started").options();
    options.killDescendants = true;

    auto process = std::optional<Proc::Process> {};
    process.emplace(options);
    check(process->launched());
    check(waitUntilExited(*process));

    auto stopwatch = eacp::Time::Stopwatch {};
    process.reset();
    check(stopwatch.elapsedMilliseconds() < descendantsEndWithinMilliseconds);
};

auto tKillAfterExit =
    test("ProcessDescendants/killAfterTheChildExitedEndsWhatItStarted") = []
{
    auto options = HarnessScript {}.spawnSleeping(10000).options();
    options.killDescendants = true;

    auto process = Proc::Process {options};
    check(waitUntilExited(process));

    auto stopwatch = eacp::Time::Stopwatch {};
    process.kill();
    process.wait();
    check(stopwatch.elapsedMilliseconds() < descendantsEndWithinMilliseconds);
};
} // namespace ProcessDescendantsTests
