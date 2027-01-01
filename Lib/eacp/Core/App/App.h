#pragma once

#include "../Utils/Common.h"
#include "AppEnvironment.h"
#include "Shutdown.h"

namespace eacp::Apps
{
struct AppBase
{
    virtual ~AppBase() = default;
};

template <typename T>
struct App : AppBase
{
    template <typename... Args>
    explicit App(Args&&... args)
        : app(std::forward<Args>(args)...)
    {
    }

    T app;
};

using AppHandle = OwningPointer<AppBase>;
using AppFactory = Callback;

AppHandle& getGlobalApp();
AppFactory& getAppFactory();

void destroyApp();

// What run<T>() returns; reset on each run(). Any thread.
void setReturnValue(int returnValue);
int getReturnValue();

void quit();
void quit(int returnValue);

// Any thread; returns at once and recreates the app on the next loop turn.
void restart();

// True when run<T>() was called from inside a dynamic library.
bool isRunningAsPlugin();

namespace Detail
{
void runAsPlugin(const AppFactory& createFunc);

// `args` are copied and passed to T's constructor on every construction, so T
// takes them by value or const reference.
template <typename T, typename... Args>
AppFactory makeAppFactory(Args&&... args)
{
    return [... capturedArgs = std::forward<Args>(args)]
    { getGlobalApp().template create<App<T>>(capturedArgs...); };
}

int runAppFactory(const AppFactory& createFunc);
int finishRootLoop();
} // namespace Detail

template <typename T, typename... Args>
int run(Args&&... args)
{
    return Detail::runAppFactory(
        Detail::makeAppFactory<T>(std::forward<Args>(args)...));
}

template <typename T>
int run(int argc, char* argv[])
{
    setCommandLineArgs(argc, argv);
    return run<T>();
}

// Runs `func` once on the first loop turn, then quits.
int run(const Callback& func);

// A std::exception escaping `body` is printed to stderr and exits with 1.
int runConsole(int argc, char* argv[], const std::function<int()>& body);

// For a command line setCommandLineArgs() has already stored.
int runConsole(const std::function<int()>& body);

// runConsole with no event loop: callAsync and callAfter work runs only while
// `body` pumps, as with EventLoop::runFor. Call on main()'s thread.
int runTool(int argc, char* argv[], const std::function<int()>& body);

// For a command line setCommandLineArgs() has already stored.
int runTool(const std::function<int()>& body);

} // namespace eacp::Apps
