#include "Common.h"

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

auto tRejectWithExceptionKeepsItsType =
    test("Async/waitFor/rejectWithExceptionKeepsItsType") = []
{
    auto promise = AsyncPromise<int>();
    auto async = promise.get();

    callAsync(
        [promise]
        { promise.reject(std::make_exception_ptr(std::out_of_range("past end"))); });

    auto message = std::string();
    try
    {
        async.waitFor(eacp::Time::MS {1000});
    }
    catch (const std::out_of_range& e)
    {
        message = e.what();
    }
    check(message == "past end");
};

auto tThenReceivesRejectedExceptionMessage =
    test("Async/then/receivesRejectedExceptionMessage") = []
{
    auto promise = AsyncPromise<int>();
    promise.reject(std::make_exception_ptr(std::out_of_range("past end")));

    auto received = std::string();
    promise.get().then([](int) {}, [&](const std::string& e) { received = e; });

    check(received == "past end");
};

auto tRejectWithNullThrowsAsyncError =
    test("Async/waitFor/rejectWithNullExceptionThrowsAsyncError") = []
{
    auto promise = AsyncPromise<int>();
    promise.reject(std::exception_ptr {});

    auto threw = false;
    try
    {
        promise.get().waitFor(eacp::Time::MS {1000});
    }
    catch (const AsyncError&)
    {
        threw = true;
    }
    check(threw);
};

auto tWorkerThreadResolvesViaCallAsync =
    test("Async/waitFor/workerThreadResolves") = []
{
    if constexpr (!eacp::Platform::hasThreads())
        return;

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
