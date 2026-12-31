#include "ProcessChildModes.h"
#include "StopRequest.h"

#include <eacp/Core/Utils/Strings.h>
#include <eacp/Core/Utils/Time.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

namespace ProcessChildModes
{
namespace
{
constexpr auto modeArgumentIndex = 2;
constexpr auto firstModeParameterIndex = 3;
constexpr auto unknownModeExitCode = 2;
constexpr auto inputChunkSize = 4096;
constexpr auto stopRequestTimeoutExitCode = 3;
constexpr auto stopRequestDeadline = eacp::Time::MS {30000};

void writeAndFlush(std::FILE* stream, const std::string& text)
{
    std::fputs(text.c_str(), stream);
    std::fflush(stream);
}

int copyInputToOutputUntilEndOfFile(const std::string&)
{
    char chunk[inputChunkSize];

    while (auto bytesRead = std::fread(chunk, 1, sizeof(chunk), stdin))
        std::fwrite(chunk, 1, bytesRead, stdout);

    std::fflush(stdout);
    return 0;
}

int writeLineToError(const std::string& text)
{
    writeAndFlush(stderr, text + "\n");
    return 0;
}

int exitWithCode(const std::string& code)
{
    return std::stoi(code);
}

int sleepForSeconds(const std::string& seconds)
{
    eacp::Time::sleep(
        eacp::Time::MS {static_cast<std::int64_t>(std::stoi(seconds)) * 1000});
    return 0;
}

int writeOneTwoThreeAcrossBothStreams(const std::string&)
{
    writeAndFlush(stdout, "one\n");
    writeAndFlush(stderr, "two\n");
    writeAndFlush(stdout, "three\n");
    return 0;
}

int printEnvironmentVariable(const std::string& name)
{
    writeAndFlush(stdout, eacp::getEnvValue(name));
    return 0;
}

void writeReadyLine()
{
    writeAndFlush(stdout, std::string {readyLine} + '\n');
}

template <typename Condition>
bool waitFor(Condition condition)
{
    return eacp::Time::waitUntil(condition, stopRequestDeadline);
}

bool waitForStopRequest()
{
    return waitFor(StopRequest::wasRequested);
}

void announceReady(const std::string& markerFile)
{
    std::ofstream {markerFile + readyFileSuffix} << readyLine;
    writeReadyLine();
}

int writeMarkerOnStopRequest(const std::string& markerFile)
{
    StopRequest::installHandler();
    announceReady(markerFile);

    if (!waitForStopRequest())
        return stopRequestTimeoutExitCode;

    std::ofstream {markerFile} << stoppedMarkerText;
    return stoppedExitCode;
}

// The grandchild is started with no options of its own, so it stays in this
// child's process group: only a request sent to the whole group reaches it.
int writeMarkersOnStopRequestWithGrandchild(const std::string& markerFile)
{
    StopRequest::installHandler();

    auto grandchild = eacp::Processes::Process {
        createChildOptions(awaitStopRequest, {markerFile + grandchildSuffix})};

    if (!waitFor(
            [&] { return eacp::Strings::contains(grandchild.output(), readyLine); }))
        return stopRequestTimeoutExitCode;

    announceReady(markerFile);

    if (!waitForStopRequest())
        return stopRequestTimeoutExitCode;

    waitFor([&] { return !grandchild.isRunning(); });
    std::ofstream {markerFile} << stoppedMarkerText;
    return stoppedExitCode;
}

int sleepForSecondsOnceReady(const std::string& seconds)
{
    writeReadyLine();
    return sleepForSeconds(seconds);
}

int forwardShellGrandchild(const std::string& script)
{
    const auto result = eacp::Processes::run("sh", {"-c", script});
    writeAndFlush(stdout, result.output);
    writeAndFlush(stderr, result.errorOutput);
    return result.exitCode;
}

int sleepForSecondsWithGrandchild(const std::string& seconds)
{
    auto options = createChildOptions(sleepSeconds, {seconds});
    options.captureOutput = false;

    const auto grandchild = eacp::Processes::Process {std::move(options)};
    writeAndFlush(stdout, std::to_string(grandchild.id()) + '\n');
    return sleepForSeconds(seconds);
}

struct ChildMode
{
    std::string_view name;
    int (*run)(const std::string& parameter);
};

constexpr ChildMode childModes[] = {
    {echoInput, copyInputToOutputUntilEndOfFile},
    {writeError, writeLineToError},
    {exitWith, exitWithCode},
    {sleepSeconds, sleepForSeconds},
    {writeBothStreams, writeOneTwoThreeAcrossBothStreams},
    {printEnvironment, printEnvironmentVariable},
    {awaitStopRequest, writeMarkerOnStopRequest},
    {awaitStopRequestWithGrandchild, writeMarkersOnStopRequestWithGrandchild},
    {sleepWhenReady, sleepForSecondsOnceReady},
    {runShellGrandchild, forwardShellGrandchild},
    {sleepWithGrandchild, sleepForSecondsWithGrandchild},
};
} // namespace

eacp::Processes::ProcessOptions
    createChildOptions(const std::string& mode,
                       const eacp::Vector<std::string>& modeArguments)
{
    auto arguments = eacp::Vector<std::string> {flag, mode};

    for (auto& argument: modeArguments)
        arguments.push_back(argument);

    return {eacp::Files::executablePath().str(), arguments};
}

bool isChildModeRequested(int argc, char** argv)
{
    return argc > modeArgumentIndex && std::string_view {argv[1]} == flag;
}

int runChildMode(int argc, char** argv)
{
    const auto mode = std::string_view {argv[modeArgumentIndex]};
    const auto parameter = std::string {
        argc > firstModeParameterIndex ? argv[firstModeParameterIndex] : ""};

    for (auto& childMode: childModes)
        if (childMode.name == mode)
            return childMode.run(parameter);

    return unknownModeExitCode;
}
} // namespace ProcessChildModes
