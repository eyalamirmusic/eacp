// The POSIX half of requestStop() and newProcessGroup: the child leads a process
// group of its own, and the request is SIGTERM, which needs no group.

#include "ProcessStopping.h"

#include <csignal>
#include <fstream>
#include <unistd.h>

using namespace nano;
namespace Proc = eacp::Processes;

namespace
{
Proc::Process startSleepingChild(bool newProcessGroup)
{
    auto options = ProcessChildModes::createChildOptions(
        ProcessChildModes::sleepSeconds, {"30"});
    options.newProcessGroup = newProcessGroup;
    return Proc::Process {std::move(options)};
}

// An ignored signal stays ignored in the child, and a runner started by nohup or
// in the background ignores SIGHUP or SIGINT.
Proc::Process startSleeperEndedBy(int signal)
{
    const auto previous = std::signal(signal, SIG_DFL);
    auto process = Proc::Process {ProcessStopping::sleeperInItsOwnGroup()};
    std::signal(signal, previous);
    return process;
}

void checkForwardedSignalEndsChild(int signal)
{
    auto process = startSleeperEndedBy(signal);
    check(ProcessStopping::becomesReady(process));
    check(process.sendSignal(signal));

    check(ProcessStopping::exitCodeOnceStopped(process) == 128 + signal);
}

// /proc/<pid>/stat is "pid (comm) state ...", with comm up to the last ')'.
bool isZombie(pid_t pid)
{
    auto file = std::ifstream {"/proc/" + std::to_string(pid) + "/stat"};
    auto stat = std::string {};
    std::getline(file, stat);

    const auto nameEnd = stat.rfind(')');
    return nameEnd != std::string::npos && stat.substr(nameEnd).starts_with(") Z");
}

// An orphan is reaped by the init process, and a container's may never do it:
// kill(pid, 0) goes on succeeding for the zombie.
bool hasEndedOrIsZombie(pid_t pid)
{
    return ::kill(pid, 0) != 0 || isZombie(pid);
}
} // namespace

auto tNewProcessGroupLeads =
    test("Process/newProcessGroup/childLeadsItsOwnGroup") = []
{
    auto process = startSleepingChild(true);
    check(process.launched());

    const auto pid = (pid_t) process.id();
    check(getpgid(pid) == pid);

    process.kill();
    process.wait();
};

auto tDefaultGroupIsShared =
    test("Process/newProcessGroup/offByDefaultSharesTheLaunchersGroup") = []
{
    auto process = startSleepingChild(false);
    check(process.launched());
    check(getpgid((pid_t) process.id()) == getpgrp());

    process.kill();
    process.wait();
};

auto tRequestStopWithoutAGroup =
    test("Process/requestStop/withoutAGroupStillReachesTheChild") = []
{
    auto dir = scratchDirectory("process-request-stop-no-group");
    auto marker = dir / "stopped.txt";

    auto process = Proc::Process {ProcessStopping::stoppableChild(marker)};
    check(ProcessStopping::becomesReady(process));
    check(process.requestStop());

    check(ProcessStopping::exitCodeOnceStopped(process)
          == ProcessChildModes::stoppedExitCode);
    check(ProcessStopping::stoppedGracefully(marker));
};

auto tRequestStopWithoutHandler =
    test("Process/requestStop/childWithoutAHandlerEndsBySigterm") = []
{
    auto process = Proc::Process {ProcessStopping::sleeperInItsOwnGroup()};
    check(ProcessStopping::becomesReady(process));
    check(process.requestStop());

    check(ProcessStopping::exitCodeOnceStopped(process) == 128 + SIGTERM);
};

auto tSendSignalInterrupt =
    test("Process/sendSignal/childWithoutAHandlerEndsBySigint") = []
{ checkForwardedSignalEndsChild(SIGINT); };

auto tSendSignalHangUp =
    test("Process/sendSignal/childWithoutAHandlerEndsBySighup") = []
{ checkForwardedSignalEndsChild(SIGHUP); };

auto tSendSignalTrapped =
    test("Process/sendSignal/aChildThatTrapsItExitsWithItsOwnCode") = []
{
    auto dir = scratchDirectory("process-send-signal-trapped");
    auto marker = dir / "stopped.txt";

    auto process = Proc::Process {ProcessStopping::stoppableChild(marker)};
    check(ProcessStopping::becomesReady(process));
    check(process.sendSignal(SIGINT));

    check(ProcessStopping::exitCodeOnceStopped(process)
          == ProcessChildModes::stoppedExitCode);
    check(ProcessStopping::stoppedGracefully(marker));
};

auto tSendSignalAfterExit =
    test("Process/sendSignal/falseOnceTheChildHasExited") = []
{
    auto process = Proc::Process {
        ProcessChildModes::createChildOptions(ProcessChildModes::exitWith, {"0"})};
    check(process.launched());
    check(process.wait() == 0);
    check(!process.sendSignal(SIGINT));
};

auto tSendSignalWhileWaiting =
    test("Process/sendSignal/answersWhileAnotherThreadWaits") = []
{
    auto dir = scratchDirectory("process-send-signal-while-waiting");
    auto marker = dir / "stopped.txt";

    auto options = ProcessStopping::stoppableChild(marker);
    options.captureOutput = false;

    auto process = Proc::Process {std::move(options)};
    check(ProcessStopping::readyFileAppears(marker));

    auto aboutToWait = std::promise<void> {};
    auto exitCode = std::async(std::launch::async,
                               [&]
                               {
                                   aboutToWait.set_value();
                                   return process.wait();
                               });
    aboutToWait.get_future().wait();

    auto sent =
        std::async(std::launch::async, [&] { return process.sendSignal(SIGINT); });
    const auto answered =
        ProcessStopping::arrivesWithin(sent, eacp::Time::MS {3000});
    check(answered);

    if (!answered
        || !ProcessStopping::arrivesWithin(exitCode, ProcessStopping::exitDeadline))
        process.kill();

    check(sent.get());
    check(exitCode.get() == ProcessChildModes::stoppedExitCode);
    check(ProcessStopping::stoppedGracefully(marker));
};

auto tTimeLimitKillsDescendants =
    test("Process/timeLimit/killDescendantsEndsWhatTheChildStarted") = []
{
    auto options = ProcessChildModes::createChildOptions(
        ProcessChildModes::sleepWithGrandchild, {"30"});
    options.killDescendants = true;
    options.timeLimit = eacp::Time::MS {1500};

    const auto result = Proc::run(std::move(options));
    check(result.timedOut);
    check(result.exitCode == 128 + SIGKILL);
    check(!result.output.empty());

    if (result.output.empty())
        return;

    const auto grandchild = (pid_t) std::stol(result.output);
    check(grandchild > 0);
    check(eacp::Time::waitUntil([&] { return hasEndedOrIsZombie(grandchild); },
                                ProcessStopping::exitDeadline));
};

auto tSendSignalReachesTheGroup =
    test("Process/sendSignal/reachesTheWholeGroup") = []
{
    auto dir = scratchDirectory("process-send-signal-group");
    auto marker = dir / "stopped.txt";

    auto options = ProcessChildModes::createChildOptions(
        ProcessChildModes::awaitStopRequestWithGrandchild, {marker.string()});
    options.newProcessGroup = true;

    auto process = Proc::Process {std::move(options)};
    check(ProcessStopping::becomesReady(process));
    check(process.sendSignal(SIGINT));

    check(ProcessStopping::exitCodeOnceStopped(process)
          == ProcessChildModes::stoppedExitCode);
    check(ProcessStopping::stoppedGracefully(marker));
    check(ProcessStopping::stoppedGracefully(
        ProcessStopping::withSuffix(marker, ProcessChildModes::grandchildSuffix)));
};
