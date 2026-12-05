#include "Common.h"
#include "Gate.h"
#include "ThreadNames.h"

#include <atomic>
#include <stdexcept>
#include <string>

using namespace nano;
using eacp::Threads::Async;
using eacp::Threads::AsyncError;
using eacp::Threads::AsyncPromise;
using eacp::Threads::callAsync;

auto tWaitForReturnsResolvedValue =
    test("Async/waitFor/resolvedValueIsReturned") = []
{
    auto promise = AsyncPromise<int>();
    auto async = promise.get();

    callAsync([promise] { promise.resolve(42); });

    auto value = async.waitFor(eacp::Time::MS {1000});

    check(value == 42);
};

auto tWaitForThrowsOnReject = test("Async/waitFor/rejectionThrowsAsyncError") = []
{
    auto promise = AsyncPromise<int>();
    auto async = promise.get();

    callAsync([promise] { promise.reject("boom"); });

    auto threw = false;
    try
    {
        async.waitFor(eacp::Time::MS {1000});
    }
    catch (const AsyncError& e)
    {
        threw = true;
        check(std::string {e.what()} == "boom");
    }

    check(threw);
};

auto tWaitForThrowsOnTimeout = test("Async/waitFor/timeoutThrowsAsyncError") = []
{
    auto promise = AsyncPromise<int>();
    auto async = promise.get();

    auto threw = false;
    try
    {
        async.waitFor(eacp::Time::MS {50});
    }
    catch (const AsyncError&)
    {
        threw = true;
    }

    check(threw);
    check(!async.isReady());
};

auto tAlreadyResolvedReturnsWithoutPumping =
    test("Async/waitFor/alreadyResolvedSkipsLoop") = []
{
    auto promise = AsyncPromise<std::string>();
    auto async = promise.get();
    promise.resolve("hello");

    auto value = async.waitFor(eacp::Time::MS {1000});

    check(value == "hello");
    check(async.isReady());
};

auto tVoidWaitForResolves = test("Async/waitFor/voidResolves") = []
{
    auto promise = AsyncPromise<>();
    auto async = promise.get();

    callAsync([promise] { promise.resolve(); });

    async.waitFor(eacp::Time::MS {1000});
    check(async.isResolved());
};

auto tVoidWaitForRejects = test("Async/waitFor/voidRejects") = []
{
    auto promise = AsyncPromise<>();
    auto async = promise.get();

    callAsync([promise] { promise.reject("nope"); });

    auto threw = false;
    try
    {
        async.waitFor(eacp::Time::MS {1000});
    }
    catch (const AsyncError& e)
    {
        threw = true;
        check(std::string {e.what()} == "nope");
    }
    check(threw);
};

auto tThenFiresAfterResolve = test("Async/then/firesAfterResolve") = []
{
    auto promise = AsyncPromise<int>();
    auto async = promise.get();

    auto received = 0;
    async.then([&](int v) { received = v; });

    callAsync(
        [promise]
        {
            promise.resolve(7);
            callAsync([] { eacp::Threads::stopEventLoop(); });
        });
    eacp::Threads::runEventLoopFor(eacp::Time::MS {1000});

    check(received == 7);
};

auto tThenFiresImmediatelyIfAlreadyResolved =
    test("Async/then/firesImmediatelyIfAlreadyResolved") = []
{
    auto promise = AsyncPromise<int>();
    promise.resolve(99);
    auto async = promise.get();

    auto received = 0;
    async.then([&](int v) { received = v; });

    check(received == 99);
};

auto tThenInvokesErrorCallback = test("Async/then/invokesErrorCallback") = []
{
    auto promise = AsyncPromise<int>();
    auto async = promise.get();

    auto received = std::string();
    async.then([](int) {}, [&](const std::string& e) { received = e; });

    callAsync(
        [promise]
        {
            promise.reject("bad");
            callAsync([] { eacp::Threads::stopEventLoop(); });
        });
    eacp::Threads::runEventLoopFor(eacp::Time::MS {1000});

    check(received == "bad");
};

auto tWorkerThreadResolvesViaCallAsync =
    test("Async/waitFor/workerThreadResolves") = []
{
    auto promise = AsyncPromise<int>();
    auto async = promise.get();

    auto worker = eacp::Threads::Thread(
        [promise]
        {
            eacp::Time::sleepMS(30);
            callAsync([promise] { promise.resolve(123); });
        });

    auto value = async.waitFor(eacp::Time::MS {2000});
    worker.join();

    check(value == 123);
};

namespace LaunchAsyncTests
{
using eacp::Threads::isMainThread;
using eacp::Threads::launchAsync;
using eacp::Threads::runEventLoopUntil;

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

auto tLaunchAsyncValue = test("Async/launchAsync/valueArrivesOnTheMainThread") = []
{
    constexpr auto expectedValue = 42;
    auto work = WorkThread {};
    auto received = 0;
    auto receivedOnMainThread = false;

    auto async = launchAsync<int>(
        [&]
        {
            work.recordCurrentThread();
            return expectedValue;
        },
        {.name = "Launch Async"});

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

auto tLaunchAsyncVoid = test("Async/launchAsync/voidWorkResolves") = []
{
    auto ran = std::atomic<bool> {false};
    auto resolved = false;

    auto async = launchAsync<void>([&] { ran = true; });
    async.then([&] { resolved = isMainThread(); });

    check(settles(async));
    check(ran);
    check(resolved);
};

auto tLaunchAsyncThrows = test("Async/launchAsync/aThrowArrivesAsTheError") = []
{
    auto valueCalled = false;
    auto error = std::string {};
    auto errorOnMainThread = false;

    auto async =
        launchAsync<int>([]() -> int { throw std::runtime_error {"work failed"}; });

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

auto tLaunchAsyncUnknown = test("Async/launchAsync/aNonStandardThrowIsRejected") = []
{
    auto error = std::string {};
    auto async = launchAsync<void>([] { throw 42; });

    async.then([] {}, [&](const std::string& message) { error = message; });

    check(settles(async));
    check(async.isRejected());
    check(error == eacp::Threads::detail::launchAsyncUnknownFailure);
};
} // namespace LaunchAsyncTests
