#include "Common.h"

#include <eacp/Core/Threads/Async.h>

#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>

#include <chrono>
#include <functional>

using namespace nano;

// Only main()'s stack can suspend through JSPI. A handler the browser calls
// directly - an input event, an animation frame, a fetch callback - runs on a
// stack of its own, and a blocking call there must be refused, not trap with
// a SuspendError that aborts the program.
namespace BrowserCallbackTests
{
using namespace eacp;
using namespace eacp::Threads;

constexpr auto bound = Time::MS {5000};

std::function<void()>& browserCallbackBody()
{
    static auto body = std::function<void()> {[] {}};
    return body;
}
} // namespace BrowserCallbackTests

extern "C"
{
    EMSCRIPTEN_KEEPALIVE void eacpTestBrowserCallback()
    {
        BrowserCallbackTests::browserCallbackBody()();
    }
}

// clang-format off
EM_JS_DEPS(eacpTestBrowserCallback, "$callUserCallback");

EM_JS(void, eacpTestEnterFromBrowser, (), {
    setTimeout(function() { callUserCallback(_eacpTestBrowserCallback); }, 0);
});
// clang-format on

namespace BrowserCallbackTests
{
void runFromBrowser(std::function<void()> body)
{
    browserCallbackBody() = std::move(body);
    eacpTestEnterFromBrowser();
}

double millisecondsSince(std::chrono::steady_clock::time_point start)
{
    auto elapsed = std::chrono::steady_clock::now() - start;
    return std::chrono::duration<double, std::milli>(elapsed).count();
}

auto tRunForIsRefused = test("BrowserCallback/runForReturnsAtOnce") = []
{
    auto returned = false;
    auto stopped = true;
    auto waited = 0.0;

    runFromBrowser(
        [&]
        {
            auto start = std::chrono::steady_clock::now();
            stopped = runEventLoopFor(Time::MS {200});
            waited = millisecondsSince(start);
            returned = true;
        });

    check(runEventLoopUntil([&] { return returned; }, bound));
    check(!stopped);
    check(waited < 150.0);
};

auto tWaitForIsRefused = test("BrowserCallback/waitForThrowsWithoutWaiting") = []
{
    auto returned = false;
    auto threw = false;
    auto promise = AsyncPromise<int> {};

    runFromBrowser(
        [&]
        {
            try
            {
                promise.get().waitFor(Time::MS {200});
            }
            catch (const AsyncError&)
            {
                threw = true;
            }

            returned = true;
        });

    check(runEventLoopUntil([&] { return returned; }, bound));
    check(threw);

    promise.resolve(7);
    check(promise.get().waitFor(bound) == 7);
};

auto tUntilIsRefused = test("BrowserCallback/runEventLoopUntilGivesUp") = []
{
    auto returned = false;
    auto met = true;
    auto waited = 0.0;

    runFromBrowser(
        [&]
        {
            auto start = std::chrono::steady_clock::now();
            met = runEventLoopUntil([] { return false; }, Time::MS {200});
            waited = millisecondsSince(start);
            returned = true;
        });

    check(runEventLoopUntil([&] { return returned; }, bound));
    check(!met);
    check(waited < 150.0);
};

auto tCanWaitAnswers = test("BrowserCallback/canWaitAnswersForTheStack") = []
{
    auto returned = false;
    auto canWaitThere = true;

    check(canWaitForEventLoop());

    runFromBrowser(
        [&]
        {
            canWaitThere = canWaitForEventLoop();
            returned = true;
        });

    check(runEventLoopUntil([&] { return returned; }, bound));
    check(!canWaitThere);

    auto fromCallAsync = false;
    callAsync([&] { fromCallAsync = canWaitForEventLoop(); });
    check(runEventLoopUntil([&] { return fromCallAsync; }, bound));
};

// The suspended pump beneath the refused one still waits, and still ends.
auto tPumpBeneathStillWaits = test("BrowserCallback/thePumpBeneathStillWaits") = []
{
    auto returned = false;

    runFromBrowser(
        [&]
        {
            runEventLoopFor(Time::MS {50});
            returned = true;
        });

    check(runEventLoopUntil([&] { return returned; }, bound));

    auto start = std::chrono::steady_clock::now();
    check(!runEventLoopFor(Time::MS {60}));
    check(millisecondsSince(start) >= 50.0);
};
} // namespace BrowserCallbackTests
