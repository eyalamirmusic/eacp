#include "EventLoop-Web.h"
#include "CallAfter.h"
#include "EventLoop.h"
#include "ThreadPool.h"
#include "WebThreadMode-Web.h"
#include "../App/App.h"
#include "../Utils/Console.h"
#include "../Utils/Logging.h"
#include "../Utils/Singleton.h"

#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <optional>
#include <stdexcept>

extern "C"
{
    __attribute__((weak)) bool eacpWebHasNestedPump()
    {
        return false;
    }

    __attribute__((weak)) bool eacpWebCanSuspend()
    {
        return false;
    }

    __attribute__((weak)) void eacpWebSuspendUntilWoken(double) {}

    __attribute__((weak)) void eacpWebWakeSuspended() {}

    EMSCRIPTEN_KEEPALIVE void eacpWebFireCallAfter();
}

// clang-format off
EM_JS_DEPS(eacpWebCallAfter, "$callUserCallback");

EM_JS(void, eacpWebArmCallAfterTimeout, (double delayMs), {
    clearTimeout(Module["eacpCallAfterTimeout"]);
    Module["eacpCallAfterTimeout"] = setTimeout(function() {
        Module["eacpCallAfterTimeout"] = undefined;
        callUserCallback(_eacpWebFireCallAfter);
    }, delayMs);
});

EM_JS(void, eacpWebDisarmCallAfterTimeout, (), {
    clearTimeout(Module["eacpCallAfterTimeout"]);
    Module["eacpCallAfterTimeout"] = undefined;
});
// clang-format on

namespace eacp::Threads
{
namespace
{
struct WebLoop
{
    Vector<Callback> queue;
    bool drainScheduled = false;
    bool rootRunning = false;
    bool quitRequested = false;
    bool stopRequested = false;

    int pumpDepth = 0;
};

WebLoop& getLoop()
{
    return Singleton::get<WebLoop>();
}

bool loopIsRunning(const WebLoop& loop)
{
    return loop.rootRunning || loop.pumpDepth > 0;
}

void drainPending(WebLoop& loop)
{
    auto pending = std::exchange(loop.queue, {});

    for (auto& callback: pending)
        callback();
}

void runScheduledDrain(void*);

void scheduleDrain(WebLoop& loop)
{
    if (loop.pumpDepth > 0)
    {
        eacpWebWakeSuspended();
        return;
    }

    if (!loopIsRunning(loop))
        return;

    if (!std::exchange(loop.drainScheduled, true))
        emscripten_set_immediate(runScheduledDrain, nullptr);
}

void scheduleDrainIfPending(WebLoop& loop)
{
    if (!loop.queue.empty())
        scheduleDrain(loop);
}

void runScheduledDrain(void*)
{
    auto& loop = getLoop();
    loop.drainScheduled = false;

    if (loop.pumpDepth > 0)
        eacpWebWakeSuspended();
    else if (loopIsRunning(loop))
        drainPending(loop);
}

struct PumpScope
{
    explicit PumpScope(WebLoop& loopToUse)
        : loop(loopToUse)
    {
        ++loop.pumpDepth;
    }

    ~PumpScope()
    {
        --loop.pumpDepth;
        scheduleDrainIfPending(loop);
    }

    PumpScope(const PumpScope&) = delete;
    PumpScope& operator=(const PumpScope&) = delete;

    WebLoop& loop;
};

void suspendUntilWoken(Time::MS timeout)
{
    eacpWebSuspendUntilWoken(static_cast<double>(timeout.count));
}

bool pumpUntilStoppedOrDue(WebLoop& loop, Time::MS timeout)
{
    auto scope = PumpScope {loop};
    auto deadline = Time::Deadline {timeout};

    while (true)
    {
        drainPending(loop);

        if (loop.quitRequested || std::exchange(loop.stopRequested, false))
            return true;

        if (deadline.expired())
            return false;

        suspendUntilWoken(deadline.remaining());
    }
}

void finishRootLoop(void*)
{
    emscripten_force_exit(Apps::Detail::finishRootLoop());
}

[[noreturn]] void refuseNestedPump()
{
    constexpr auto message =
        "Threads::runEventLoopFor: the web's main thread cannot wait for its own "
        "event loop unless the executable links eacp-core-nested-pump";

    Console::printError(message);
    throw std::logic_error {message};
}

void refuseWaitOutsideMainStack()
{
    static constinit auto said = Logging::OnceFlag {};

    if (!said.claim())
        return;

    Console::printError(
        "Threads::runEventLoopFor: a handler the browser calls directly (an "
        "input event, an animation frame, a timeout) cannot wait for the event "
        "loop on the web, since only main()'s stack can suspend: the wait is "
        "skipped. Wait from main() or from a callAsync callback instead");
}

void refuseWait()
{
    if (!eacpWebHasNestedPump())
        refuseNestedPump();

    refuseWaitOutsideMainStack();
}

using CallAfterClock = std::chrono::steady_clock;

double millisecondsUntil(CallAfterClock::time_point due)
{
    auto left = due - CallAfterClock::now();
    return std::chrono::duration<double, std::milli>(left).count();
}

struct CallAfterTimers
{
    CallAfterTimers() = default;
    ~CallAfterTimers() { eacpWebDisarmCallAfterTimeout(); }

    CallAfterTimers(const CallAfterTimers&) = delete;
    CallAfterTimers& operator=(const CallAfterTimers&) = delete;

    std::multimap<CallAfterClock::time_point, Callback> pending;
    std::optional<CallAfterClock::time_point> armedFor;
};

CallAfterTimers& getCallAfterTimers()
{
    return Singleton::get<CallAfterTimers>();
}

void armCallAfterTimeout(CallAfterTimers& timers)
{
    if (timers.pending.empty())
        return;

    auto nearest = timers.pending.begin()->first;

    if (timers.armedFor && *timers.armedFor <= nearest)
        return;

    timers.armedFor = nearest;
    eacpWebArmCallAfterTimeout(std::max(0.0, millisecondsUntil(nearest)));
}

void fireCallAfter()
{
    auto& timers = getCallAfterTimers();
    timers.armedFor.reset();

    while (!timers.pending.empty()
           && timers.pending.begin()->first <= CallAfterClock::now())
    {
        callAsync(timers.pending.begin()->second);
        timers.pending.erase(timers.pending.begin());
    }

    armCallAfterTimeout(timers);
}
} // namespace

void EventLoop::run()
{
    auto& loop = getLoop();
    loop.quitRequested = false;
    loop.rootRunning = true;

    if (!eacpWebHasNestedPump())
    {
        scheduleDrainIfPending(loop);
        WebThreadMode::holdRootLoopOpen();
        emscripten_exit_with_live_runtime();
    }

    {
        auto scope = PumpScope {loop};

        while (!loop.quitRequested)
        {
            drainPending(loop);

            if (!loop.quitRequested)
                suspendUntilWoken(Time::MS {-1});
        }
    }

    loop.rootRunning = false;
}

bool EventLoop::runFor(Time::MS timeout)
{
    auto& loop = getLoop();

    if (!eacpWebCanSuspend())
    {
        if (timeout.count > 0)
            refuseWait();

        drainPending(loop);
        return false;
    }

    auto quitForPumpsBeneath = loop.pumpDepth > 0 && loop.quitRequested;
    loop.quitRequested = false;
    loop.stopRequested = false;

    auto stopped = pumpUntilStoppedOrDue(loop, timeout);
    loop.quitRequested = loop.quitRequested || quitForPumpsBeneath;
    return stopped;
}

void EventLoop::quit()
{
    if (!WebThreadMode::isMainThread())
    {
        WebThreadMode::runOnMainThread([this] { quit(); });
        return;
    }

    auto& loop = getLoop();

    if (eacpWebHasNestedPump())
    {
        loop.quitRequested = true;
        scheduleDrain(loop);
        return;
    }

    if (std::exchange(loop.rootRunning, false))
        emscripten_set_immediate(finishRootLoop, nullptr);
}

void stopEventLoop()
{
    if (!WebThreadMode::isMainThread())
    {
        WebThreadMode::runOnMainThread([] { stopEventLoop(); });
        return;
    }

    auto& loop = getLoop();
    loop.stopRequested = true;
    scheduleDrain(loop);
}

void EventLoop::call(Callback func)
{
    if (!WebThreadMode::isMainThread())
    {
        WebThreadMode::runOnMainThread([this, func = std::move(func)]
                                       { call(func); });
        return;
    }

    auto& loop = getLoop();
    loop.queue.add(std::move(func));
    scheduleDrain(loop);
}

void scheduleStartup(const Callback& func)
{
    callAsync(func);
}

void callAfter(Time::MS delay, Callback func)
{
    if (!WebThreadMode::isMainThread())
    {
        WebThreadMode::runOnMainThread([delay, func = std::move(func)]
                                       { callAfter(delay, func); });
        return;
    }

    if (delay.count <= 0)
    {
        callAsync(func);
        return;
    }

    auto& timers = getCallAfterTimers();
    auto due = CallAfterClock::now() + std::chrono::milliseconds {delay.count};
    timers.pending.emplace(due, std::move(func));
    armCallAfterTimeout(timers);
}

void stopCallAfterScheduler()
{
    auto& timers = getCallAfterTimers();
    auto dropped = std::exchange(timers.pending, {});

    eacpWebDisarmCallAfterTimeout();
    timers.armedFor.reset();
}

bool isEventLoopRunning()
{
    return loopIsRunning(getLoop());
}

bool canWaitForEventLoop()
{
    return eacpWebCanSuspend();
}

void attachCurrentThreadAsMain() {}

void detachCurrentThreadAsMain()
{
    Apps::Detail::runShutdownCallbacks();
    stopCallAfterScheduler();
}

void stopProcessRootLoop() {}
} // namespace eacp::Threads

void eacpWebFireCallAfter()
{
    eacp::Threads::fireCallAfter();
}
