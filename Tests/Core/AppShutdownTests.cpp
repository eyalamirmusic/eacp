#include "Common.h"

using namespace nano;

namespace AppShutdownTests
{
using eacp::Apps::addShutdownCallback;
using eacp::Apps::createAppScoped;
using eacp::Apps::ShutdownOrder;
using eacp::Apps::Detail::runShutdownCallbacks;
using eacp::Apps::Detail::shutdownCallbackCount;
using eacp::Threads::ThreadPool;

using Log = std::vector<std::string>;

// The cases that start threads or the ShutdownHarness child, neither of which
// the web has.
constexpr bool hasThreadsAndProcesses()
{
    return eacp::Platform::hasThreads();
}

struct Recorder
{
    Recorder(Log& logToUse, std::string nameToUse)
        : log(logToUse)
        , name(std::move(nameToUse))
    {
    }

    ~Recorder() { log.push_back(name + " destroyed"); }

    Log& log;
    std::string name;
};

// Also stops the shared pool and joins launched threads, whose shutdown
// callbacks anything earlier in this process may have registered.
void startEmpty()
{
    runShutdownCallbacks();
}

int normalCount()
{
    return shutdownCallbackCount(ShutdownOrder::normal);
}

int lastCount()
{
    return shutdownCallbackCount(ShutdownOrder::last);
}

auto tLastRegisteredRunsFirst =
    test("AppShutdown/callbacksRunLastRegisteredFirst") = []
{
    startEmpty();
    auto log = Log {};

    addShutdownCallback([&] { log.push_back("a"); });
    addShutdownCallback([&] { log.push_back("b"); });
    addShutdownCallback([&] { log.push_back("c"); });
    check(normalCount() == 3);

    runShutdownCallbacks();

    check(log == Log {"c", "b", "a"});
};

auto tEachRunsOnce = test("AppShutdown/eachCallbackRunsOnceAndTheListEmpties") = []
{
    startEmpty();
    auto runs = 0;

    addShutdownCallback([&] { ++runs; });
    runShutdownCallbacks();
    runShutdownCallbacks();

    check(runs == 1);
    check(normalCount() == 0);

    addShutdownCallback([&] { ++runs; });
    runShutdownCallbacks();

    check(runs == 2, "a later shutdown runs only what was added since");
};

auto tEmptyCallbackIsIgnored = test("AppShutdown/anEmptyCallbackIsIgnored") = []
{
    startEmpty();
    addShutdownCallback({});
    check(normalCount() == 0);
};

auto tRegisteredDuringShutdownRuns =
    test("AppShutdown/aCallbackAddedWhileTheyRunRunsInTheSamePass") = []
{
    startEmpty();
    auto log = Log {};

    addShutdownCallback([&] { log.push_back("first"); });
    addShutdownCallback(
        [&]
        {
            log.push_back("second");
            addShutdownCallback([&] { log.push_back("added"); });
        });

    runShutdownCallbacks();

    check(log == Log {"second", "added", "first"});
    check(normalCount() == 0);
};

auto tAppScopedLivesUntilShutdown =
    test("AppShutdown/anAppScopedObjectLivesUntilShutdown") = []
{
    startEmpty();
    auto log = Log {};

    auto& first = createAppScoped<Recorder>(log, "first");
    addShutdownCallback([&] { log.push_back("callback"); });
    auto& second = createAppScoped<Recorder>(log, "second");

    check(first.name == "first");
    check(second.name == "second");
    check(log.empty());

    runShutdownCallbacks();

    check(log == Log {"second destroyed", "callback", "first destroyed"});
};

auto tAppScopedDestroyedBeforeTheNextCallback =
    test("AppShutdown/anAppScopedObjectIsGoneBeforeTheCallbackBeforeItRuns") = []
{
    startEmpty();
    auto log = Log {};
    auto alive = false;

    struct Flag
    {
        explicit Flag(bool& flagToUse)
            : flag(flagToUse)
        {
            flag = true;
        }

        ~Flag() { flag = false; }

        bool& flag;
    };

    addShutdownCallback([&] { log.push_back(alive ? "alive" : "gone"); });
    createAppScoped<Flag>(alive);
    check(alive);

    runShutdownCallbacks();

    check(log == Log {"gone"});
};

auto tRegistrationIsThreadSafe =
    test("AppShutdown/callbacksAddedFromManyThreadsAllRunOnce") = []
{
    if constexpr (!hasThreadsAndProcesses())
        return;

    startEmpty();

    constexpr auto threadCount = 8;
    constexpr auto perThread = 200;
    auto runs = std::atomic<int> {0};
    auto workers = std::vector<eacp::Threads::Thread>(threadCount);

    for (auto& worker: workers)
        worker.start(
            [&]
            {
                for (auto i = 0; i < perThread; ++i)
                    addShutdownCallback([&] { ++runs; });
            });

    for (auto& worker: workers)
        worker.join();

    check(normalCount() == threadCount * perThread);

    runShutdownCallbacks();

    check(runs == threadCount * perThread);
    check(normalCount() == 0);
};

auto tRegistrationWhileRunningIsSafe =
    test("AppShutdown/callbacksAddedFromAThreadWhileTheyRunAreKept") = []
{
    if constexpr (!hasThreadsAndProcesses())
        return;

    startEmpty();

    constexpr auto total = 500;
    auto runs = std::atomic<int> {0};
    auto added = std::atomic<bool> {false};
    auto worker = eacp::Threads::Thread {};

    worker.start(
        [&]
        {
            for (auto i = 0; i < total; ++i)
                addShutdownCallback([&] { ++runs; });

            added = true;
        });

    while (!added)
        runShutdownCallbacks();

    worker.join();
    runShutdownCallbacks();

    check(runs == total);
};

auto tLastRunsAfterEveryNormal =
    test("AppShutdown/lastCallbacksRunAfterEveryNormalOneLastRegisteredFirst") = []
{
    startEmpty();
    auto log = Log {};

    addShutdownCallback([&] { log.push_back("last a"); }, ShutdownOrder::last);
    addShutdownCallback([&] { log.push_back("normal a"); });
    addShutdownCallback(
        [&]
        {
            log.push_back("last b");
            addShutdownCallback([&] { log.push_back("normal from last b"); });
        },
        ShutdownOrder::last);
    addShutdownCallback(
        [&]
        {
            log.push_back("normal b");
            addShutdownCallback([&] { log.push_back("normal from normal b"); });
        });

    check(normalCount() == 2);
    check(lastCount() == 2);

    runShutdownCallbacks();

    check(log
          == Log {"normal b",
                  "normal from normal b",
                  "normal a",
                  "last b",
                  "normal from last b",
                  "last a"});
    check(normalCount() == 0);
    check(lastCount() == 0);
};

auto tSharedPoolRegistersItsStop =
    test("AppShutdown/theSharedPoolRegistersItsStopAgainAfterEachPass") = []
{
    startEmpty();
    auto& pool = ThreadPool::shared();

    for (auto pass = 0; pass < 2; ++pass)
    {
        check(lastCount() == 0);
        pool.submit([] {});
        pool.submit([] {});
        pool.waitUntilIdle();
        check(lastCount() == 1, "one stop, however much was submitted");

        runShutdownCallbacks();
        check(lastCount() == 0);
    }
};

auto tLaunchRegistersItsJoin =
    test("AppShutdown/launchRegistersItsJoinAgainAfterEachPass") = []
{
    if constexpr (!hasThreadsAndProcesses())
        return;

    startEmpty();

    for (auto pass = 0; pass < 2; ++pass)
    {
        auto finished = std::atomic<int> {0};

        check(lastCount() == 0);
        eacp::Threads::launch([&] { ++finished; });
        eacp::Threads::launch([&] { ++finished; });
        check(lastCount() == 1, "one join, however many were launched");

        runShutdownCallbacks();
        check(finished == 2);
        check(eacp::Threads::launchedThreadCount() == 0);
        check(lastCount() == 0);
    }
};

auto tNormalCallbacksCanUseThePool =
    test("AppShutdown/normalCallbacksCanStillUseThePoolAndLaunch") = []
{
    if constexpr (!hasThreadsAndProcesses())
        return;

    startEmpty();
    auto poolRan = std::atomic<bool> {false};
    auto launchedRan = std::atomic<bool> {false};

    addShutdownCallback(
        [&]
        {
            ThreadPool::shared().submit([&] { poolRan = true; });
            ThreadPool::shared().waitUntilIdle();
            eacp::Threads::launch(
                [&]
                {
                    eacp::Time::sleepMS(20);
                    launchedRan = true;
                });
        });

    runShutdownCallbacks();

    check(poolRan);
    check(launchedRan, "the join runs after the callback that launched");
    check(eacp::Threads::launchedThreadCount() == 0);
};

auto tPoolTaskLaunchingDuringTheStopIsJoined =
    test("AppShutdown/aThreadAPoolTaskLaunchesWhileThePoolStopsIsJoined") = []
{
    if constexpr (!hasThreadsAndProcesses())
        return;

    startEmpty();
    auto started = std::atomic<bool> {false};
    auto launchedRan = std::atomic<bool> {false};

    ThreadPool::shared().submit(
        [&]
        {
            started = true;
            eacp::Time::sleepMS(50);
            eacp::Threads::launch(
                [&]
                {
                    eacp::Time::sleepMS(20);
                    launchedRan = true;
                });
        });

    while (!started)
        eacp::Time::sleepMS(1);

    runShutdownCallbacks();

    check(launchedRan);
    check(eacp::Threads::launchedThreadCount() == 0);
    check(lastCount() == 0);
};

std::string harnessOutput(const std::string& mode)
{
    auto result = eacp::Processes::run(EACP_SHUTDOWN_HARNESS, {mode});
    check(result.exited);
    check(result.exitCode == 0);

    auto text = result.output;
    std::erase(text, '\r');
    return text;
}

auto tRunShutsDownInOrder =
    test("AppShutdown/runDestroysTheAppThenRunsCallbacksThenJoinsThreads") = []
{
    if constexpr (!hasThreadsAndProcesses())
        return;

    check(harnessOutput("order")
          == "app destroyed\n"
             "last scoped destroyed\n"
             "middle callback\n"
             "added during shutdown\n"
             "first scoped destroyed\n"
             "pool task ran during shutdown\n"
             "first callback\n"
             "launched thread joined after the callbacks\n"
             "app's last callback\n"
             "run returned\n");
};

auto tRestartStopsThePoolAndJoinsThreads =
    test("AppShutdown/restartStopsThePoolAndJoinsLaunchedThreads") = []
{
    if constexpr (!hasThreadsAndProcesses())
        return;

    check(harnessOutput("threadedRestart")
          == "first app's launched thread joined: yes\n"
             "first app's running pool task finished: yes\n"
             "first app's queued pool work dropped: yes\n"
             "first app's unjoined thread still running: yes\n"
             "second app's launched thread joined: yes\n"
             "second app's running pool task finished: yes\n"
             "first app's unjoined thread finished: yes\n");
};

auto tRestartRunsTheCallbacks =
    test("AppShutdown/restartRunsTheFirstAppsCallbacksBeforeTheSecondStarts") = []
{
    if constexpr (!hasThreadsAndProcesses())
        return;

    check(harnessOutput("restart")
          == "app 1 created\n"
             "app 1 destroyed\n"
             "scoped 1 destroyed\n"
             "app 2 created\n"
             "app 2 destroyed\n"
             "scoped 2 destroyed\n"
             "run returned\n");
};

auto tSecondRunStartsFresh = test("AppShutdown/eachRunRunsOnlyItsOwnCallbacks") = []
{
    if constexpr (!hasThreadsAndProcesses())
        return;

    check(harnessOutput("twice")
          == "run 1 callback\n"
             "run 1 returned\n"
             "run 1 launched thread joined: yes\n"
             "run 1 pool task finished: yes\n"
             "run 2 callback\n"
             "run 2 returned\n"
             "run 2 launched thread joined: yes\n"
             "run 2 pool task finished: yes\n");
};

auto tDetachRunsTheCallbacks =
    test("AppShutdown/detachCurrentThreadAsMainRunsTheCallbacks") = []
{
    if constexpr (!hasThreadsAndProcesses())
        return;

    check(harnessOutput("detach")
          == "hosted scoped destroyed\n"
             "detached\n"
             "launched thread joined: yes\n");
};

// The web has no child to run these in, so its suite, which links the nested
// pump, runs the app itself; each group is a process of its own there.
void runALaterLoop()
{
    eacp::Threads::runEventLoopFor(eacp::Time::MS {200});
}

bool runLeavesACallAfterThatFires()
{
    auto fired = std::make_shared<bool>(false);

    eacp::Apps::run(
        [fired]
        {
            eacp::Threads::callAfter(eacp::Time::MS {50},
                                     [fired] { *fired = true; });
        });

    runALaterLoop();
    return *fired;
}

struct AppLeavingACallAfter
{
    AppLeavingACallAfter()
    {
        eacp::Threads::callAfter(eacp::Time::MS {50}, [] { fired = true; });
        eacp::Apps::quit();
    }

    static inline auto fired = false;
};

void forgetTheApp()
{
    eacp::Apps::getGlobalApp().reset();
    eacp::Apps::getAppFactory() = {};
}

bool appLeavesACallAfterThatFires()
{
    forgetTheApp();
    AppLeavingACallAfter::fired = false;

    eacp::Apps::run<AppLeavingACallAfter>();

    runALaterLoop();
    forgetTheApp();
    return AppLeavingACallAfter::fired;
}

auto tRunDropsPendingCallAfters =
    test("AppShutdown/runDropsTheCallAftersItLeft") = []
{
    if constexpr (hasThreadsAndProcesses())
        check(harnessOutput("callAfter") == "callAfter fired: no\n");
    else
        check(!runLeavesACallAfterThatFires());
};

auto tRunTDropsPendingCallAfters =
    test("AppShutdown/runOfAnAppDropsTheCallAftersItLeft") = []
{
    if constexpr (hasThreadsAndProcesses())
        check(harnessOutput("appCallAfter") == "callAfter fired: no\n");
    else
        check(!appLeavesACallAfterThatFires());
};
} // namespace AppShutdownTests
