#pragma once

#include <eacp/Core/Process/Process.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace eacp::Gallery
{
struct DemoOutputInbox;

struct DemoLaunch
{
    // The gallery's own executable when empty, so `--demo <name>` reaches it.
    std::string executable;
    Vector<std::string> arguments;

    // A console demo's stdout and stderr, merged in the order it wrote them, go
    // to onOutput; without it the child prints wherever the gallery does.
    bool captureOutput = false;

    // Both on the main thread, from poll(). Neither may destroy the DemoProcess.
    std::function<void(std::string_view)> onOutput = [](std::string_view) {};
    std::function<void(int exitCode)> onExit = [](int) {};
};

// A demo running as a child process of the gallery, so each has its own event
// loop and windows, one that quits or crashes takes nothing else with it, and a
// console one's output can be read off its pipes. Destroying it ends a child
// still running.
class DemoProcess
{
public:
    explicit DemoProcess(DemoLaunch launchToUse);
    ~DemoProcess();

    DemoProcess(const DemoProcess&) = delete;
    DemoProcess& operator=(const DemoProcess&) = delete;

    bool launched() const;

    // True from launch until poll() has reported the exit.
    bool isRunning() const;
    int getExitCode() const;

    // Hands what the child printed since the last call to onOutput and, once it
    // has exited and its output is all read, its exit code to onExit. The
    // owner calls it from a timer; nothing is delivered between calls.
    void poll();

    // Asks the child to end now. poll() reports the exit when it has.
    void stop();

private:
    void deliverOutput();

    DemoLaunch launch;
    std::shared_ptr<DemoOutputInbox> inbox;
    Processes::Process process;
    bool exited = false;
    int exitCode = -1;
};
} // namespace eacp::Gallery
