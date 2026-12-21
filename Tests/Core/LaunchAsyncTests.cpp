#include "Common.h"
#include "../Gate.h"
#include "ThreadNames.h"

#include <eacp/Core/Threads/LaunchAsync.h>

#include <atomic>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>

using namespace nano;

namespace LaunchAsyncTests
{
using namespace eacp;
using namespace eacp::Threads;

constexpr auto unknownFailureMessage =
    "Threads::launchAsync: work threw an unknown exception";
constexpr auto cancelledMessage =
    "Threads::launchAsync: cancelled before it started";
constexpr auto refusedMessage =
    "Threads::launchAsync: refused by a stopping pool or a closing group";
constexpr auto pumpAfterDroppingTheGroup = Time::MS {50};
constexpr auto refusalAttempts = 5000;

struct WorkThread
{
    std::atomic<bool> ranOnMainThread {true};
    std::string name;

    void recordCurrentThread()
    {
        ranOnMainThread = isMainThread();
        name = currentThreadNameForTest();
    }
};

template <typename T>
bool settles(const Async<T>& async)
{
    return runEventLoopUntil([&] { return async.isReady(); }, threadTestBound);
}

template <typename Target>
bool waitUntilSubmitIsRefused(Target& target)
{
    for (auto attempt = 0; attempt < refusalAttempts; ++attempt)
    {
        if (!target.submit([] {}))
            return true;

        Time::sleep(Time::MS {1});
    }

    return false;
}

template <typename T>
std::string rejectionOf(const Async<T>& async)
{
    auto error = std::string {};
    async.then([](auto&&...) {},
               [&](const std::string& message) { error = message; });
    return error;
}

auto tValue = test("LaunchAsync/deducedValueArrivesOnTheMainThread") = []
{
    constexpr auto expectedValue = 42;
    auto work = WorkThread {};
    auto received = 0;
    auto receivedOnMainThread = false;

    auto async = launchAsync(
        [&]
        {
            work.recordCurrentThread();
            return expectedValue;
        },
        {.name = "Launch Async"});

    static_assert(std::is_same_v<decltype(async), Async<int>>);

    async.then(
        [&](int value)
        {
            received = value;
            receivedOnMainThread = isMainThread();
        });

    check(settles(async));
    check(async.isResolved());
    check(received == expectedValue);
    check(receivedOnMainThread);
    check(!work.ranOnMainThread);
    check(work.name == "Launch Async");
};

auto tVoid = test("LaunchAsync/voidWorkResolves") = []
{
    auto ran = std::atomic<bool> {false};
    auto resolvedOnMainThread = false;

    auto async = launchAsync([&] { ran = true; });

    static_assert(std::is_same_v<decltype(async), Async<void>>);

    async.then([&] { resolvedOnMainThread = isMainThread(); });

    check(settles(async));
    check(ran);
    check(resolvedOnMainThread);
};

auto tMoveOnly = test("LaunchAsync/moveOnlyWorkRuns") = []
{
    constexpr auto ownedValue = 7;
    auto owned = std::make_unique<int>(ownedValue);
    auto received = 0;

    auto async = launchAsync([owned = std::move(owned)] { return *owned; });
    async.then([&](int value) { received = value; });

    check(settles(async));
    check(received == ownedValue);
};

auto tThrows = test("LaunchAsync/aStdExceptionArrivesAsTheError") = []
{
    auto valueCalled = false;
    auto error = std::string {};
    auto errorOnMainThread = false;

    auto async =
        launchAsync([]() -> int { throw std::runtime_error {"work failed"}; });

    async.then([&](int) { valueCalled = true; },
               [&](const std::string& message)
               {
                   error = message;
                   errorOnMainThread = isMainThread();
               });

    check(settles(async));
    check(async.isRejected());
    check(!valueCalled);
    check(error == "work failed");
    check(errorOnMainThread);
};

auto tUnknown = test("LaunchAsync/aNonStandardThrowIsRejected") = []
{
    constexpr auto thrownValue = 42;
    auto error = std::string {};
    auto async = launchAsync([] { throw thrownValue; });

    async.then([] {}, [&](const std::string& message) { error = message; });

    check(settles(async));
    check(async.isRejected());
    check(error == unknownFailureMessage);
};

auto tPool = test("LaunchAsync/runsOnAThreadOfTheGivenPool") = []
{
    auto pool = ThreadPool {{.threadCount = 1}};
    auto ranOnPoolThread = std::atomic<bool> {false};
    auto resolvedOnMainThread = false;
    auto received = std::string {};

    auto async = launchAsync(
        [&]
        {
            ranOnPoolThread = pool.isPoolThread();
            return std::string {"pooled"};
        },
        pool);

    async.then(
        [&](const std::string& value)
        {
            received = value;
            resolvedOnMainThread = isMainThread();
        });

    check(settles(async));
    check(received == "pooled");
    check(ranOnPoolThread);
    check(resolvedOnMainThread);
};

auto tCancelled = test("LaunchAsync/cancelledBeforeStartingIsRejected") = []
{
    auto pool = ThreadPool {{.threadCount = 1}};
    auto started = Gate {};
    auto release = Gate {};
    auto error = std::string {};

    pool.submit(
        [&]
        {
            started.open();
            release.wait();
        });
    check(started.wait());

    auto queuedRan = std::atomic<bool> {false};
    auto async = launchAsync([&] { queuedRan = true; }, pool);
    async.then([] {}, [&](const std::string& message) { error = message; });

    check(pool.cancelPending() == 1);
    release.open();

    check(settles(async));
    check(async.isRejected());
    check(error == cancelledMessage);
    check(!queuedRan);
};

auto tGroupGone = test("LaunchAsync/aDestroyedTaskGroupDropsTheResult") = []
{
    auto pool = ThreadPool {{.threadCount = 1}};
    auto started = Gate {};
    auto continuationRan = false;
    auto async = Async<int> {};

    {
        auto group = TaskGroup {pool};
        async = launchAsync(
            [&]
            {
                started.open();
                return 1;
            },
            group);
        async.then([&](int) { continuationRan = true; },
                   [&](const std::string&) { continuationRan = true; });
        check(started.wait());
    }

    runEventLoopFor(pumpAfterDroppingTheGroup);

    check(!async.isReady());
    check(!continuationRan);
};

auto tStoppingPool = test("LaunchAsync/aStoppingPoolRefusesAndRejects") = []
{
    auto pool = ThreadPool {{.threadCount = 1}};
    auto started = Gate {};
    auto sawRefusal = std::atomic<bool> {false};
    auto refusedRan = std::atomic<bool> {false};
    auto async = Async<int> {};

    pool.submit(
        [&]
        {
            started.open();
            sawRefusal = waitUntilSubmitIsRefused(pool);
            async = launchAsync(
                [&]
                {
                    refusedRan = true;
                    return 1;
                },
                pool);
        });

    check(started.wait());
    pool.stop();

    check(sawRefusal);
    check(settles(async));
    check(async.isRejected());
    check(rejectionOf(async) == refusedMessage);
    check(!refusedRan);
};

auto tClosingGroup = test("LaunchAsync/aClosingGroupRefusesAndRejects") = []
{
    auto pool = ThreadPool {{.threadCount = 1}};
    auto started = Gate {};
    auto sawRefusal = std::atomic<bool> {false};
    auto refusedRan = std::atomic<bool> {false};
    auto async = Async<void> {};

    {
        auto group = TaskGroup {pool};
        group.submit(
            [&]
            {
                started.open();
                sawRefusal = waitUntilSubmitIsRefused(group);
                async = launchAsync([&] { refusedRan = true; }, group);
            });

        check(started.wait());
    }

    check(sawRefusal);
    check(settles(async));
    check(async.isRejected());
    check(rejectionOf(async) == refusedMessage);
    check(!refusedRan);
};
} // namespace LaunchAsyncTests
