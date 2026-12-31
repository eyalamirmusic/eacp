#pragma once

#include "../Utils/Common.h"
#include "../Utils/Time.h"

#include <functional>
#include <optional>
#include <string_view>

namespace eacp::Threads
{
template <typename T>
class Async;
} // namespace eacp::Threads

namespace eacp::Processes
{
struct EnvironmentVariable
{
    std::string name;
    std::string value;
};

struct ProcessOptions
{
    std::string executable;
    Vector<std::string> arguments;
    std::string workingDirectory;
    Vector<EnvironmentVariable> environment;

    // Replaces executable and arguments when non-empty: verbatim on Windows,
    // split by tokeniseCommandLine() on POSIX, with no shell.
    std::string commandLine {};

    // When false the child inherits the launcher's stdio.
    bool captureOutput = true;

    // stderr goes into output(), interleaved; needs captureOutput.
    bool mergeErrorOutput = false;

    // Called on the reader thread with each raw chunk of output (may split
    // UTF-8), before it is appended to output(); needs captureOutput.
    std::function<void(std::string_view)> onOutput {};

    // The child outlives the Process and the launcher; implies no capture.
    bool detached = false;

    // Windows only: no console window for a console-subsystem child.
    bool noWindow = false;

    // requestStop() and sendSignal() then reach the child's whole group; on
    // Windows the child starts with Ctrl+C disabled. Ignored when detached.
    bool newProcessGroup = false;

    // terminate(), kill() and destroying the Process before wait() also end
    // what the child started. Ignored when detached.
    bool killDescendants = false;

    // Counted from launch: once it passes, wait() and run() kill() the child and
    // return without waiting for descendants, which run on unless
    // killDescendants is set. Ignored when detached.
    std::optional<Time::MS> timeLimit {};
};

struct ProcessResult
{
    bool launched = false;
    bool exited = false;
    int exitCode = -1;
    std::string output;
    std::string errorOutput;

    // The time limit cut the run short: the output may be incomplete, and
    // exitCode is the killed child's.
    bool timedOut = false;
};

// Owns the child: one still running at destruction is killed and reaped.
class Process
{
public:
    explicit Process(ProcessOptions options);

    Process(const std::string& executable,
            const Vector<std::string>& arguments = {});

    ~Process();

    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
    Process(Process&&) noexcept = default;

    [[nodiscard]] bool launched() const;
    [[nodiscard]] bool isRunning() const;
    [[nodiscard]] long id() const;

    bool writeToInput(const std::string& data);
    void closeInput();

    // One thread at a time; isRunning(), requestStop() and sendSignal() stay
    // callable from others meanwhile.
    int wait();

    // Whether wait() ran into ProcessOptions::timeLimit.
    [[nodiscard]] bool timedOut() const;

    void terminate();
    void kill();

    // Returns whether the request was sent. On Windows it needs newProcessGroup
    // and a console shared with this process.
    bool requestStop();

    // POSIX only: returns whether the signal was sent, always false elsewhere.
    // Not async-signal-safe: call it from a thread, not from a signal handler.
    bool sendSignal(int signal);

    [[nodiscard]] std::string output() const;
    [[nodiscard]] std::string errorOutput() const;

private:
    struct Native;
    Pimpl<Native> impl;
};

long currentProcessId();

// Whitespace outside double quotes separates tokens; quotes stay in every
// token but the first.
Vector<std::string> tokeniseCommandLine(std::string_view line);

// Blocks the calling thread; the child's stdin is closed first.
ProcessResult run(ProcessOptions options);
ProcessResult run(const std::string& executable,
                  const Vector<std::string>& arguments = {});

// Resolves on the main thread.
Threads::Async<ProcessResult> runAsync(ProcessOptions options);
} // namespace eacp::Processes
