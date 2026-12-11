#include <eacp/Core/Core.h>

#include <atomic>
#include <memory>
#include <string>

// Runs Apps::run the way a real program does, for AppShutdownTests to read the
// order the shutdown sequence leaves on stdout. argv[1] names the case. Other
// threads print only where the order is fixed; elsewhere they set a flag the
// main thread reports.
namespace
{
using eacp::Apps::addShutdownCallback;
using eacp::Apps::createAppScoped;
using eacp::Apps::ShutdownOrder;
using eacp::Console::print;
using eacp::Threads::ThreadPool;

using Flag = std::atomic<bool>;

struct Recorder
{
    explicit Recorder(std::string nameToUse)
        : name(std::move(nameToUse))
    {
    }

    ~Recorder() { print(name + " destroyed"); }

    std::string name;
};

void report(const std::string& what, bool value)
{
    print(what + ": " + (value ? "yes" : "no"));
}

bool waitFor(const Flag& flag)
{
    return eacp::Time::waitUntil(
        [&] { return flag.load(); }, eacp::Time::MS {5000}, eacp::Time::MS {1});
}

void sleepThenSet(Flag& flag)
{
    eacp::Time::sleepMS(50);
    flag = true;
}

// Returns once a pool thread has taken the task, so a stop cannot drop it.
void runPoolTaskUntilShutdown(Flag& done)
{
    auto started = std::make_shared<Flag>(false);

    ThreadPool::shared().submit(
        [started, &done]
        {
            *started = true;
            sleepThenSet(done);
        });

    waitFor(*started);
}

Flag normalCallbacksDone {false};

void waitForTheNormalCallbacks()
{
    print(waitFor(normalCallbacksDone) ? "launched thread joined after the callbacks"
                                       : "launched thread timed out");
}

void runPoolTaskFromShutdown()
{
    auto& pool = ThreadPool::shared();
    pool.submit([] { print("pool task ran during shutdown"); });
    pool.waitUntilIdle();
}

struct OrderApp
{
    OrderApp()
    {
        addShutdownCallback([] { print("app's last callback"); },
                            ShutdownOrder::last);

        addShutdownCallback(
            []
            {
                runPoolTaskFromShutdown();
                print("first callback");
                normalCallbacksDone = true;
            });

        createAppScoped<Recorder>("first scoped");

        addShutdownCallback(
            []
            {
                print("middle callback");
                addShutdownCallback([] { print("added during shutdown"); });
            });

        createAppScoped<Recorder>("last scoped");

        eacp::Threads::launch(waitForTheNormalCallbacks);

        eacp::Apps::quit();
    }

    ~OrderApp() { print("app destroyed"); }
};

int constructions = 0;

struct RestartingApp
{
    RestartingApp()
        : instance(eacp::Strings::toString(++constructions))
    {
        print("app " + instance + " created");
        createAppScoped<Recorder>("scoped " + instance);

        if (constructions == 1)
            eacp::Apps::restart();
        else
            eacp::Apps::quit();
    }

    ~RestartingApp() { print("app " + instance + " destroyed"); }

    std::string instance;
};

struct ThreadFlags
{
    Flag launchedDone {false};
    Flag poolTaskDone {false};
    Flag unjoinedReleased {false};
    Flag unjoinedDone {false};
    std::atomic<int> queuedRan {0};
};

ThreadFlags firstApp;
ThreadFlags secondApp;

constexpr auto queuedTaskCount = 64;

void startThreadWork(ThreadFlags& flags)
{
    runPoolTaskUntilShutdown(flags.poolTaskDone);

    for (auto task = 0; task < queuedTaskCount; ++task)
        ThreadPool::shared().submit(
            [&flags]
            {
                eacp::Time::sleepMS(20);
                ++flags.queuedRan;
            });

    eacp::Threads::launch([&flags] { sleepThenSet(flags.launchedDone); });

    auto unjoined = eacp::Threads::ThreadOptions {};
    unjoined.joinAtShutdown = false;
    eacp::Threads::launch(
        [&flags]
        {
            waitFor(flags.unjoinedReleased);
            flags.unjoinedDone = true;
        },
        unjoined);
}

struct ThreadedRestartApp
{
    ThreadedRestartApp()
    {
        ++constructions;

        if (constructions == 1)
        {
            startThreadWork(firstApp);
            eacp::Apps::restart();
            return;
        }

        report("first app's launched thread joined", firstApp.launchedDone);
        report("first app's running pool task finished", firstApp.poolTaskDone);
        report("first app's queued pool work dropped",
               firstApp.queuedRan < queuedTaskCount);
        report("first app's unjoined thread still running", !firstApp.unjoinedDone);
        firstApp.unjoinedReleased = true;

        startThreadWork(secondApp);
        secondApp.unjoinedReleased = true;
        eacp::Apps::quit();
    }
};

int runOrder()
{
    auto result = eacp::Apps::run<OrderApp>();
    print("run returned");
    return result;
}

int runRestart()
{
    auto result = eacp::Apps::run<RestartingApp>();
    print("run returned");
    return result;
}

int runThreadedRestart()
{
    auto result = eacp::Apps::run<ThreadedRestartApp>();
    report("second app's launched thread joined", secondApp.launchedDone);
    report("second app's running pool task finished", secondApp.poolTaskDone);
    report("first app's unjoined thread finished", waitFor(firstApp.unjoinedDone));
    waitFor(secondApp.unjoinedDone);
    return result;
}

int runTwice()
{
    for (auto pass: {"1", "2"})
    {
        auto name = std::string {pass};
        auto launchedDone = Flag {false};
        auto poolTaskDone = Flag {false};

        eacp::Apps::run(
            [&]
            {
                addShutdownCallback([name] { print("run " + name + " callback"); });
                runPoolTaskUntilShutdown(poolTaskDone);
                eacp::Threads::launch([&] { sleepThenSet(launchedDone); });
            });

        print("run " + name + " returned");
        report("run " + name + " launched thread joined", launchedDone);
        report("run " + name + " pool task finished", poolTaskDone);
    }

    return 0;
}

// A callAfter run() left pending would otherwise land in the next loop that
// runs, after the app it may refer to is gone.
struct AppLeavingACallAfter
{
    AppLeavingACallAfter()
    {
        eacp::Threads::callAfter(eacp::Time::MS {50}, [] { fired = true; });
        eacp::Apps::quit();
    }

    static inline auto fired = false;
};

void runALaterLoop()
{
    eacp::Threads::runEventLoopFor(eacp::Time::MS {200});
}

int runLeavingACallAfter()
{
    auto fired = std::make_shared<bool>(false);

    eacp::Apps::run(
        [fired]
        {
            eacp::Threads::callAfter(eacp::Time::MS {50},
                                     [fired] { *fired = true; });
        });

    runALaterLoop();
    report("callAfter fired", *fired);
    return 0;
}

int runAppLeavingACallAfter()
{
    eacp::Apps::run<AppLeavingACallAfter>();

    runALaterLoop();
    report("callAfter fired", AppLeavingACallAfter::fired);
    return 0;
}

int runDetach()
{
    auto launchedDone = Flag {false};

    eacp::Threads::attachCurrentThreadAsMain();
    createAppScoped<Recorder>("hosted scoped");
    eacp::Threads::launch([&] { sleepThenSet(launchedDone); });
    eacp::Threads::detachCurrentThreadAsMain();

    print("detached");
    report("launched thread joined", launchedDone);
    return 0;
}
} // namespace

int main(int argc, char* argv[])
{
    auto mode = argc > 1 ? std::string {argv[1]} : std::string {};

    if (mode == "order")
        return runOrder();

    if (mode == "restart")
        return runRestart();

    if (mode == "threadedRestart")
        return runThreadedRestart();

    if (mode == "twice")
        return runTwice();

    if (mode == "detach")
        return runDetach();

    if (mode == "callAfter")
        return runLeavingACallAfter();

    if (mode == "appCallAfter")
        return runAppLeavingACallAfter();

    print("unknown mode");
    return 2;
}
