#include <eacp/Core/Core.h>
#include <eacp/Core/Utils/Strings.h>

#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>

#include <chrono>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>

// An executable without eacp-core-nested-pump, as an app is linked, can never
// wait for its loop. What waits on the loop keeps its own contract there - the
// same from main(), from a callAsync callback and from a handler the browser
// calls directly: Async::waitFor throws AsyncError, runEventLoopUntil returns
// at once, and only a direct runEventLoopFor with a positive timeout throws
// std::logic_error.

using namespace eacp;
using namespace eacp::Threads;

namespace
{
constexpr auto refusedWait = Time::MS {200};

int& failureCount()
{
    static auto count = 0;
    return count;
}

double millisecondsSince(std::chrono::steady_clock::time_point start)
{
    auto elapsed = std::chrono::steady_clock::now() - start;
    return std::chrono::duration<double, std::milli>(elapsed).count();
}

void check(const std::string& where,
           const std::string& what,
           const std::function<bool()>& passes)
{
    auto failure = std::string {};

    try
    {
        if (!passes())
            failure = "false";
    }
    catch (const std::exception& e)
    {
        failure = Strings::concat("threw ", e.what());
    }

    if (failure.empty())
    {
        Console::print(Strings::concat("  ok    ", where, ": ", what));
        return;
    }

    ++failureCount();
    Console::print(Strings::concat("  FAIL  ", where, ": ", what, ": ", failure));
}

bool waitForThrowsAsyncError()
{
    auto promise = AsyncPromise<int> {};

    try
    {
        promise.get().waitFor(refusedWait);
    }
    catch (const AsyncError&)
    {
        return true;
    }

    return false;
}

bool waitForTakesAValueQueuedBeforeIt()
{
    auto promise = AsyncPromise<int> {};
    auto resolveLater = [promise] { promise.resolve(7); };
    callAsync(resolveLater);

    return promise.get().waitFor(refusedWait) == 7;
}

bool untilGivesUpAtOnce()
{
    auto start = std::chrono::steady_clock::now();
    auto never = [] { return false; };
    auto met = runEventLoopUntil(never, refusedWait);

    return !met && millisecondsSince(start) < 150.0;
}

bool untilSeesACallbackQueuedBeforeIt()
{
    auto ran = std::make_shared<bool>(false);
    auto markRan = [ran] { *ran = true; };
    callAsync(markRan);

    auto hasRun = [ran] { return *ran; };
    return runEventLoopUntil(hasRun, refusedWait);
}

bool directPumpThrowsLogicError()
{
    try
    {
        runEventLoopFor(Time::MS {50});
    }
    catch (const std::logic_error&)
    {
        return true;
    }

    return false;
}

void runChecks(const std::string& where)
{
    auto cannotWait = [] { return !canWaitForEventLoop(); };
    check(where, "canWaitForEventLoop() is false", cannotWait);
    check(where, "Async::waitFor throws AsyncError", waitForThrowsAsyncError);
    check(where,
          "Async::waitFor returns a value a queued callback resolves",
          waitForTakesAValueQueuedBeforeIt);
    check(where,
          "runEventLoopUntil returns false at once, without throwing",
          untilGivesUpAtOnce);
    check(where,
          "runEventLoopUntil returns true once a queued callback satisfies it",
          untilSeesACallbackQueuedBeforeIt);
    check(where,
          "a direct runEventLoopFor with a positive timeout throws "
          "std::logic_error",
          directPumpThrowsLogicError);
}

void finish()
{
    auto passed = failureCount() == 0;
    Console::print(passed ? "PASS" : "FAIL");
    Apps::quit(passed ? 0 : 1);
}
} // namespace

extern "C"
{
    EMSCRIPTEN_KEEPALIVE void eacpNoPumpWaitFromBrowser()
    {
        runChecks("a browser callback");
        finish();
    }
}

// clang-format off
EM_JS_DEPS(eacpNoPumpWaitFromBrowser, "$callUserCallback");

EM_JS(void, eacpNoPumpWaitEnterFromBrowser, (), {
    setTimeout(function() { callUserCallback(_eacpNoPumpWaitFromBrowser); }, 0);
});
// clang-format on

struct NoPumpWaitHarness
{
    NoPumpWaitHarness()
    {
        runChecks("a callAsync callback");
        eacpNoPumpWaitEnterFromBrowser();
    }
};

int main()
{
    runChecks("main()");
    return Apps::run<NoPumpWaitHarness>();
}
