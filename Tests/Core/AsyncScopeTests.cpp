#include "Common.h"

#include <eacp/Core/Threads/AsyncScope.h>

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
