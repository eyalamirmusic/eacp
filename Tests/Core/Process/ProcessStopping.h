#pragma once

#include "../Common.h"
#include "ProcessChildModes.h"

#include <chrono>
#include <filesystem>
#include <future>

// What the requestStop() cases share: waiting for the awaitStopRequest child to
// say it is ready, and for a child to exit, each with a deadline.
namespace ProcessStopping
{
constexpr auto readyDeadline = eacp::Time::MS {30000};
constexpr auto exitDeadline = eacp::Time::MS {10000};
constexpr auto pollInterval = eacp::Time::MS {5};

inline bool becomesReady(const eacp::Processes::Process& process)
{
    return eacp::Time::waitUntil(
        [&]
        {
            return eacp::Strings::contains(process.output(),
                                           ProcessChildModes::readyLine);
        },
        readyDeadline,
        pollInterval);
}

inline bool exitsWithin(eacp::Processes::Process& process, eacp::Time::MS deadline)
{
    return eacp::Time::waitUntil(
        [&] { return !process.isRunning(); }, deadline, pollInterval);
}

// Kills a child still running after the deadline, so a failing case never
// blocks in wait().
inline int exitCodeOnceStopped(eacp::Processes::Process& process)
{
    if (!exitsWithin(process, exitDeadline))
        process.kill();

    return process.wait();
}

inline eacp::Processes::ProcessOptions sleeperInItsOwnGroup()
{
    auto options = ProcessChildModes::createChildOptions(
        ProcessChildModes::sleepWhenReady, {"30"});
    options.newProcessGroup = true;
    return options;
}

inline eacp::Processes::ProcessOptions
    stoppableChild(const std::filesystem::path& marker)
{
    return ProcessChildModes::createChildOptions(ProcessChildModes::awaitStopRequest,
                                                 {marker.string()});
}

inline bool stoppedGracefully(const std::filesystem::path& marker)
{
    return std::filesystem::exists(marker)
           && readTestFile(marker) == ProcessChildModes::stoppedMarkerText;
}

inline std::filesystem::path withSuffix(const std::filesystem::path& marker,
                                        const char* suffix)
{
    return marker.string() + suffix;
}

// For a child whose output is not captured: its ready file instead of its
// "ready" line.
inline bool readyFileAppears(const std::filesystem::path& marker)
{
    const auto readyFile = withSuffix(marker, ProcessChildModes::readyFileSuffix);
    return eacp::Time::waitUntil([&] { return std::filesystem::exists(readyFile); },
                                 readyDeadline,
                                 pollInterval);
}

template <typename Result>
bool arrivesWithin(std::future<Result>& result, eacp::Time::MS deadline)
{
    return result.wait_for(std::chrono::milliseconds {deadline.count})
           == std::future_status::ready;
}
} // namespace ProcessStopping
