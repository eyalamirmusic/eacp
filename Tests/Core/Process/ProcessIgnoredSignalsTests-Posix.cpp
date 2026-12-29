#include "../Common.h"
#include "ProcessChildModes.h"

#include <csignal>
#include <string>

using namespace nano;
namespace Proc = eacp::Processes;

namespace
{
constexpr auto reportHowABrokenPipeEndsTheWriter =
    "{ yes 2>/dev/null; echo $? >&2; } | head -1 >/dev/null";

Proc::Process startWithDefaultSigPipe(Proc::ProcessOptions options)
{
    std::signal(SIGPIPE, SIG_DFL);
    auto process = Proc::Process {std::move(options)};
    std::signal(SIGPIPE, SIG_IGN);
    return process;
}

Proc::ProcessOptions launcherOfShell(const std::string& script)
{
    return ProcessChildModes::createChildOptions(
        ProcessChildModes::runShellGrandchild, {script});
}

Proc::ProcessOptions startedIgnoring(const std::string& signalName,
                                     const Proc::ProcessOptions& options)
{
    const auto script = "trap '' " + signalName + "; exec \"$0\" \"$@\"";
    auto arguments = eacp::Vector<std::string> {"-c", script, options.executable};

    for (auto& argument: options.arguments)
        arguments.push_back(argument);

    return {"sh", arguments};
}
} // namespace

auto tBrokenPipeEndsChild =
    test("Process/ignoredSignals/aBrokenPipeEndsTheChildBySigpipe") = []
{
    auto process =
        startWithDefaultSigPipe(launcherOfShell(reportHowABrokenPipeEndsTheWriter));

    check(process.launched());
    process.wait();
    check(process.errorOutput() == std::to_string(128 + SIGPIPE) + "\n");
};

auto tInheritedIgnoredSigPipe =
    test("Process/ignoredSignals/sigpipeIgnoredAtStartStaysIgnored") = []
{
    auto result = Proc::run(
        startedIgnoring("PIPE", launcherOfShell("kill -PIPE $$; echo survived")));

    check(result.launched);
    check(result.exitCode == 0);
    check(result.output == "survived\n");
};

auto tInheritedIgnoredSigHup =
    test("Process/ignoredSignals/sighupIgnoredAtStartStaysIgnored") = []
{
    auto result = Proc::run(
        startedIgnoring("HUP", launcherOfShell("kill -HUP $$; echo survived")));

    check(result.launched);
    check(result.exitCode == 0);
    check(result.output == "survived\n");
};
