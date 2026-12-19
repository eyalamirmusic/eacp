#pragma once

#include "../Threads/Thread.h"
#include "Process.h"

#include <functional>
#include <memory>
#include <string_view>

namespace eacp::Processes
{
// Main thread only; onOutput and onFinished are called on the main thread.
class BuildRunner
{
public:
    explicit BuildRunner(const ProcessOptions& commandToUse);
    ~BuildRunner();

    BuildRunner(const BuildRunner&) = delete;
    BuildRunner& operator=(const BuildRunner&) = delete;
    BuildRunner(BuildRunner&&) = delete;
    BuildRunner& operator=(BuildRunner&&) = delete;

    // While a run is in flight, queues exactly one more.
    void run();

    // The cancelled run still calls onFinished, with exited false.
    void cancel();

    [[nodiscard]] bool isRunning() const;
    [[nodiscard]] bool isRerunPending() const;

    std::function<void(std::string_view chunk)> onOutput = [](std::string_view) {};
    std::function<void(const ProcessResult& result)> onFinished =
        [](const ProcessResult&) {};

private:
    struct Run;

    void startRun();
    void finish(const std::shared_ptr<Run>& finishedRun,
                const ProcessResult& result);
    void joinWorker();

    ProcessOptions command;
    std::shared_ptr<Run> current;
    Threads::Thread worker;
    bool running = false;
    bool rerunPending = false;
};
} // namespace eacp::Processes
