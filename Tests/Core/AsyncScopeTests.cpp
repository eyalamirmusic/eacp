#include "Common.h"

#include <eacp/Core/Threads/AsyncScope.h>

#include <chrono>
#include <memory>
#include <thread>

using namespace nano;
using eacp::Threads::AsyncScope;

auto tAsyncScopeCallRunsWhileAlive = test("AsyncScope/call/runsWhileAlive") = []
{
    auto scope = AsyncScope();
    auto ran = false;

    scope.call([&ran] { ran = true; });
    check(!ran);

    check(eacp::Threads::flushMessageThread());
    check(ran);
};

auto tAsyncScopeCallSkippedAfterDestroy =
    test("AsyncScope/call/skippedOnceDestroyed") = []
{
    auto ran = false;

    {
        auto scope = AsyncScope();
        scope.call([&ran] { ran = true; });
    }

    check(eacp::Threads::flushMessageThread());
    check(!ran);
};

auto tAsyncScopeCallAfterRunsWhileAlive =
    test("AsyncScope/callAfter/runsWhileAlive") = []
{
    if (!eacp::Threads::canWaitForEventLoop())
        return;

    auto scope = AsyncScope();
    auto ran = false;

    scope.callAfter(eacp::Time::MS {10}, [&ran] { ran = true; });

    check(eacp::Threads::runEventLoopUntil([&ran] { return ran; },
                                           eacp::Time::MS {2000}));
};

auto tAsyncScopeCallAfterSkippedAfterDestroy =
    test("AsyncScope/callAfter/skippedOnceDestroyed") = []
{
    if (!eacp::Threads::canWaitForEventLoop())
        return;

    auto ran = false;
    auto later = false;

    {
        auto scope = AsyncScope();
        scope.callAfter(eacp::Time::MS {10}, [&ran] { ran = true; });
    }

    eacp::Threads::callAfter(eacp::Time::MS {40}, [&later] { later = true; });

    check(eacp::Threads::runEventLoopUntil([&later] { return later; },
                                           eacp::Time::MS {2000}));
    check(!ran);
};

auto tAsyncScopeWrapForwardsArguments =
    test("AsyncScope/wrap/postsWithCopiedArguments") = []
{
    auto scope = AsyncScope();
    auto received = std::string();

    auto sink = scope.wrap([&received](const std::string& text, int count)
                           { received = text + std::to_string(count); });

    {
        auto text = std::string {"frame "};
        sink(text, 3);
    }

    check(received.empty());
    check(eacp::Threads::flushMessageThread());
    check(received == "frame 3");
};

auto tAsyncScopeCallFromWorkerRuns = test("AsyncScope/call/fromWorkerThread") = []
{
    if (!eacp::Platform::hasThreads())
        return;

    auto scope = AsyncScope();
    auto ranOnMain = false;

    auto worker = eacp::Threads::Thread(
        [&scope, &ranOnMain]
        {
            scope.call([&ranOnMain] { ranOnMain = eacp::Threads::isMainThread(); });
        });
    worker.join();

    check(eacp::Threads::flushMessageThread());
    check(ranOnMain);
};

auto tAsyncScopeWrapFromWorkerSkippedAfterDestroy =
    test("AsyncScope/wrap/fromWorkerSkippedOnceDestroyed") = []
{
    if (!eacp::Platform::hasThreads())
        return;

    auto ran = false;
    auto sink = std::function<void()>();

    {
        auto scope = AsyncScope();
        sink = scope.wrap([&ran] { ran = true; });
    }

    auto worker = eacp::Threads::Thread([sink] { sink(); });
    worker.join();

    check(eacp::Threads::flushMessageThread());
    check(!ran);
};

auto tCallOnMessageThreadInlineOnMain =
    test("callOnMessageThread/runsInlineOnMainThread") = []
{
    auto ran = false;

    eacp::Threads::callOnMessageThread([&ran] { ran = true; });

    check(ran);
};

auto tCallOnMessageThreadPostsFromWorker =
    test("callOnMessageThread/postsFromWorkerThread") = []
{
    if (!eacp::Platform::hasThreads())
        return;

    auto ran = false;
    auto ranOnMain = false;

    auto worker = eacp::Threads::Thread(
        [&]
        {
            eacp::Threads::callOnMessageThread(
                [&]
                {
                    ran = true;
                    ranOnMain = eacp::Threads::isMainThread();
                });
        });
    worker.join();

    check(!ran);
    check(eacp::Threads::flushMessageThread());
    check(ranOnMain);
};

auto tCallOnMessageThreadWeakInline =
    test("callOnMessageThread/weakTargetRunsInlineWhileAlive") = []
{
    auto target = std::make_shared<int>(7);
    auto seen = 0;

    eacp::Threads::callOnMessageThread(std::weak_ptr {target},
                                       [&seen](int& value) { seen = value; });

    check(seen == 7);
};

auto tCallOnMessageThreadWeakSkipped =
    test("callOnMessageThread/weakTargetSkippedOnceGone") = []
{
    if (!eacp::Platform::hasThreads())
        return;

    auto target = std::make_shared<int>(7);
    auto ran = false;

    auto worker = eacp::Threads::Thread(
        [&]
        {
            eacp::Threads::callOnMessageThread(std::weak_ptr {target},
                                               [&ran](int&) { ran = true; });
        });
    worker.join();

    target.reset();

    check(eacp::Threads::flushMessageThread());
    check(!ran);
};

auto tAsyncScopeCallOnMessageThreadInline =
    test("AsyncScope/callOnMessageThread/runsInlineOnMainThread") = []
{
    auto scope = AsyncScope();
    auto ran = false;

    scope.callOnMessageThread([&ran] { ran = true; });

    check(ran);
};

auto tAsyncScopeCallOnMessageThreadSkipped =
    test("AsyncScope/callOnMessageThread/fromWorkerSkippedOnceDestroyed") = []
{
    if (!eacp::Platform::hasThreads())
        return;

    auto ran = false;

    {
        auto scope = AsyncScope();

        auto worker = eacp::Threads::Thread(
            [&] { scope.callOnMessageThread([&ran] { ran = true; }); });
        worker.join();
    }

    check(eacp::Threads::flushMessageThread());
    check(!ran);
};

auto tAsyncScopeDestroyedInsideOwnCallback =
    test("AsyncScope/call/ownerDestroyedInsideItsCallback") = []
{
    auto scope = std::make_unique<AsyncScope>();
    auto ran = false;

    scope->call(
        [&]
        {
            scope.reset();
            ran = true;
        });

    check(eacp::Threads::flushMessageThread());
    check(ran);
    check(scope == nullptr);
};

auto tAsyncScopeDestroyedInsideInlineCall =
    test("AsyncScope/callOnMessageThread/ownerDestroyedInsideInlineCall") = []
{
    auto scope = std::make_unique<AsyncScope>();
    auto ran = false;

    scope->callOnMessageThread(
        [&]
        {
            scope.reset();
            ran = true;
        });

    check(ran);
    check(scope == nullptr);
};

auto tAsyncScopeDestroyedOnWorker =
    test("AsyncScope/call/skippedOnceDestroyedOnWorker") = []
{
    if (!eacp::Platform::hasThreads())
        return;

    auto scope = std::make_unique<AsyncScope>();
    auto ran = false;

    scope->call([&ran] { ran = true; });

    auto worker = eacp::Threads::Thread([&scope] { scope.reset(); });
    worker.join();

    check(eacp::Threads::flushMessageThread());
    check(!ran);
};

auto tAsyncScopeWorkerDestroyWaitsForCallback =
    test("AsyncScope/call/destroyOnWorkerWaitsForRunningCallback") = []
{
    if (!eacp::Platform::hasThreads())
        return;

    auto scope = std::make_unique<AsyncScope>();
    auto started = std::atomic<bool> {false};
    auto finished = std::atomic<bool> {false};
    auto finishedBeforeDestroyReturned = false;

    scope->call(
        [&]
        {
            started = true;
            std::this_thread::sleep_for(std::chrono::milliseconds {50});
            finished = true;
        });

    auto worker = eacp::Threads::Thread(
        [&]
        {
            while (!started)
                std::this_thread::yield();

            scope.reset();
            finishedBeforeDestroyReturned = finished;
        });

    check(eacp::Threads::flushMessageThread());
    worker.join();

    check(finishedBeforeDestroyReturned);
};
