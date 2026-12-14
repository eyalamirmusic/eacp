#include "App.h"
#include "AppEnvironment.h"
#include "CommandLine.h"
#include "../Platform/Platform.h"
#include "../Threads/CallAfter.h"
#include "../Threads/EventLoop.h"
#include "../Utils/Console.h"
#include "../Utils/FilePath.h"
#include "../Utils/Singleton.h"

#include <algorithm>
#include <atomic>
#include <exception>

namespace eacp::Apps
{
AppHandle& getGlobalApp()
{
    return Singleton::get<AppHandle>();
}

AppFactory& getAppFactory()
{
    return Singleton::get<AppFactory>();
}

AppEnvironment& getAppEnvironment()
{
    return Singleton::get<AppEnvironment>();
}

Vector<std::string> utf8Arguments(int argc, const char* const* argv)
{
    auto args = Vector<std::string> {};
    args.reserve(std::max(argc, 0));

    for (auto i = 0; i < argc; ++i)
        args.emplace_back(argv[i] != nullptr ? argv[i] : "");

    Detail::recoverUtf8Arguments(args);
    return args;
}

void setCommandLineArgs(int argc, char* argv[])
{
    getAppEnvironment().commandLineArgs = utf8Arguments(argc, argv);
}

const Vector<std::string>& commandLineArgs()
{
    return getAppEnvironment().commandLineArgs;
}

void setHeadless(bool headless)
{
    getAppEnvironment().headless = headless;
    setEnv("EACP_HEADLESS", headless ? "1" : "0");
}

void destroyApp()
{
    getGlobalApp().reset();
}

namespace
{
bool s_runningAsPlugin = false;
std::atomic<int> s_returnValue {0};
Callback s_reopenHandler = [] {};
std::function<void(bool)> s_suspendHandler = [](bool) {};
bool s_suspended = false;
std::function<bool()> s_quitHandler = [] { return true; };
} // namespace

void setReopenHandler(const Callback& handler)
{
    s_reopenHandler = handler ? handler : Callback {[] {}};
}

const Callback& getReopenHandler()
{
    return s_reopenHandler;
}

void setSuspendHandler(std::function<void(bool suspended)> handler)
{
    s_suspendHandler = handler ? std::move(handler) : [](bool) {};
}

void Detail::setSuspended(bool suspended)
{
    if (suspended != s_suspended)
        s_suspendHandler(s_suspended = suspended);
}

void setQuitHandler(std::function<bool()> handler)
{
    if (handler)
        s_quitHandler = std::move(handler);
    else
        s_quitHandler = [] { return true; };
}

void requestQuit()
{
    // The policy lives here, not in the app delegate that happens to have
    // received the request: an app supplying its own delegate calls this and
    // gets the logout exemption without having to know about it.
    if (isSystemPoweringOff() || s_quitHandler())
        quit();
}

void setReturnValue(int returnValue)
{
    s_returnValue = returnValue;
}

int getReturnValue()
{
    return s_returnValue;
}

bool isRunningAsPlugin()
{
    return s_runningAsPlugin;
}

void Detail::runAsPlugin(const AppFactory& createFunc)
{
    s_runningAsPlugin = true;

    // Nothing else in a dynamic library names the thread this copy's
    // callbacks belong to, and the app is about to be scheduled onto it.
    Threads::attachCurrentThreadAsMain();
    Threads::scheduleStartup(createFunc);
}

// Quitting only stops the loop. The app is destroyed by run<T>() after the
// loop has fully unwound, never from inside a runloop callback: a callback
// can fire from a nested native pump (a window resize/drag tracking loop, a
// modal), and destroying views while the platform is mid-event-delivery on
// them is a use-after-free.
static void quitSync()
{
    // A plugin-hosted app (run<T> in a DLL) has no loop of its own; its
    // quit stops the process root loop — reachable only when an eacp copy
    // runs it (the thin-host case). Under a foreign host (a DAW),
    // stopProcessRootLoop is a no-op: quitting is the host's decision.
    if (isRunningAsPlugin())
        Threads::stopProcessRootLoop();

    Threads::getEventLoop().quit();
}

void quit()
{
    Threads::callAsync(quitSync);
}

void quit(int returnValue)
{
    setReturnValue(returnValue);
    quit();
}

int Detail::finishRootLoop()
{
    destroyApp();
    Detail::runShutdownCallbacks();
    // A callAfter the app left would land in the next loop, after the app it
    // may refer to is gone. After the pass, so no thread starts it again.
    Threads::stopCallAfterScheduler();
    return getReturnValue();
}

namespace
{
int runRootLoop(const Callback& onFirstTick)
{
    setReturnValue(0);
    // On the web, unless the executable links eacp-core-nested-pump,
    // runEventLoop does not return: it unwinds this stack to the browser as an
    // exception would, running the destructors of every caller's locals before
    // the app is constructed, and quit() calls finishRootLoop itself
    // (EventLoop-Web.cpp). So does a headless app's quit on iOS, where
    // UIApplicationMain never returns (EventLoop-iOS.mm).
    Threads::runEventLoop(onFirstTick);
    return Detail::finishRootLoop();
}
} // namespace

int Detail::runAppFactory(const AppFactory& createFunc)
{
    getAppFactory() = createFunc;

    // In a dynamic library the process executable owns the root loop —
    // running one here would fight it (or, under a foreign host, steal its
    // app delegate). Schedule the app onto the host's loop and return
    // immediately; the app is destroyed when the library's image is torn
    // down, after the host's loop has exited.
    if (Platform::isDLL())
    {
        runAsPlugin(createFunc);
        return 0;
    }

    // The single teardown point: the app is constructed on the first loop
    // tick and destroyed here on the main thread once the loop has fully
    // exited, so no native event delivery or nested pump can still be
    // referencing the views. Apps::quit() only stops the loop.
    return runRootLoop(createFunc);
}

int run(const Callback& func)
{
    // By value: on the web runEventLoop can unwind the caller's stack before
    // this runs (runRootLoop).
    return runRootLoop(
        [func]
        {
            func();
            quit();
        });
}

namespace
{
std::string programName()
{
    const auto& args = getAppEnvironment().commandLineArgs;

    if (args.empty())
        return "program";

    auto path = FilePath {args.front()};
    return path.hasExtension("exe") ? path.stem() : path.fileName();
}

int runConsoleBody(const std::function<int()>& body)
{
    try
    {
        return body();
    }
    catch (const std::exception& e)
    {
        Console::printError(Strings::concat(programName(), ": ", e.what()));
        return 1;
    }
}
} // namespace

int runConsole(int argc, char* argv[], const std::function<int()>& body)
{
    setCommandLineArgs(argc, argv);
    return runConsole(body);
}

int runConsole(const std::function<int()>& body)
{
    // run(func) quits once the callback returns and hands back the return
    // value, so setting it here is the quit(code) of an app-shaped program.
    return run(
        [body]
        {
            setDockIconVisible(false);
            setReturnValue(runConsoleBody(body));
        });
}

void restart()
{
    auto restartFunc = []
    {
        destroyApp();
        Detail::runShutdownCallbacks();

        auto& factory = getAppFactory();
        if (factory)
            factory();
    };

    Threads::callAsync(restartFunc);
}

void Detail::runChooserLater(std::function<std::optional<std::string>()> chooser,
                             FileChosenCallback onChosen)
{
    Threads::callAsync(
        [chooseFile = std::move(chooser), notifyChosen = std::move(onChosen)]
        { notifyChosen(chooseFile()); });
}

void Detail::runFilesChooserLater(std::function<Vector<std::string>()> chooser,
                                  FilesChosenCallback onChosen)
{
    Threads::callAsync(
        [chooseFiles = std::move(chooser), notifyChosen = std::move(onChosen)]
        { notifyChosen(chooseFiles()); });
}
} // namespace eacp::Apps