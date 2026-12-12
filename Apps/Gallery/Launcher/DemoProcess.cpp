#include "DemoProcess.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Files.h>

#include <utility>

namespace eacp::Gallery
{
// Where the pipe reader thread leaves output for poll() to take on the main
// thread. Shared with the reader's callback, which can run until the Process
// is gone.
struct DemoOutputInbox
{
    void add(std::string_view chunk)
    {
        auto lock = Threads::ScopedLock {mutex};
        pending.append(chunk);
    }

    std::string take()
    {
        auto lock = Threads::ScopedLock {mutex};
        return std::exchange(pending, {});
    }

    Threads::Mutex mutex;
    std::string pending;
};

namespace
{
std::string executableFor(const DemoLaunch& launch)
{
    if (!launch.executable.empty())
        return launch.executable;

    return Files::executablePath().str();
}

Processes::ProcessOptions processOptions(const DemoLaunch& launch,
                                         std::shared_ptr<DemoOutputInbox> inbox)
{
    auto options = Processes::ProcessOptions {};
    options.executable = executableFor(launch);
    options.arguments = launch.arguments;
    options.captureOutput = launch.captureOutput;
    options.mergeErrorOutput = true;
    options.onOutput = [inbox](std::string_view chunk) { inbox->add(chunk); };
    return options;
}
} // namespace

DemoProcess::DemoProcess(DemoLaunch launchToUse)
    : launch(std::move(launchToUse))
    , inbox(std::make_shared<DemoOutputInbox>())
    , process(processOptions(launch, inbox))
{
    exited = !process.launched();
}

DemoProcess::~DemoProcess() = default;

bool DemoProcess::launched() const
{
    return process.launched();
}

bool DemoProcess::isRunning() const
{
    return !exited;
}

int DemoProcess::getExitCode() const
{
    return exitCode;
}

void DemoProcess::deliverOutput()
{
    if (auto text = inbox->take(); !text.empty())
        launch.onOutput(text);
}

void DemoProcess::poll()
{
    if (exited)
        return;

    deliverOutput();

    if (process.isRunning())
        return;

    exitCode = process.wait();
    exited = true;
    deliverOutput();
    launch.onExit(exitCode);
}

void DemoProcess::stop()
{
    if (!exited)
        process.terminate();
}
} // namespace eacp::Gallery
