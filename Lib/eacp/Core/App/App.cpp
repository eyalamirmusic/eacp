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
    Threads::attachCurrentThreadAsMain();
    Threads::scheduleStartup(createFunc);
}

static void quitSync()
{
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
    Threads::stopCallAfterScheduler();
    return getReturnValue();
}

namespace
{
int runRootLoop(const Callback& onFirstTick)
{
    setReturnValue(0);
    Threads::runEventLoop(onFirstTick);
    return Detail::finishRootLoop();
}
} // namespace

int Detail::runAppFactory(const AppFactory& createFunc)
{
    getAppFactory() = createFunc;

    if (Platform::isDLL())
    {
        runAsPlugin(createFunc);
        return 0;
    }

    return runRootLoop(createFunc);
}

int run(const Callback& func)
{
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