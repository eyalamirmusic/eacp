#pragma once

#include "../Utils/Common.h"

#include <memory>

namespace eacp::Threads
{
struct EventLoop
{
    void run();
    bool runFor(Time::MS timeout);
    void quit();
    void call(Callback func);
};

EventLoop& getEventLoop();

void runEventLoop(const Callback& func = [] {});
bool runEventLoopFor(Time::MS timeout, const Callback& func = [] {});
void callAsync(const Callback& func);

// Runs func before returning on the main thread; elsewhere it is callAsync(func).
void callOnMessageThread(const Callback& func);

// func(T&) runs on the main thread, before returning when called there, and
// only if target still lives then; it holds target for the call.
template <typename T, typename Func>
void callOnMessageThread(std::weak_ptr<T> target, Func func)
{
    callOnMessageThread(
        [target = std::move(target), func = std::move(func)]() mutable
        {
            if (auto strong = target.lock())
                func(*strong);
        });
}

// Runs func once on the message thread after `delay`. Not cancellable: hold a
// Timer when the callback must be revocable.
void callAfter(Time::MS delay, Callback func);

void stopEventLoop();

// Makes the calling thread this eacp copy's main thread without running a
// loop, for a copy whose loop a host owns. Idempotent.
void attachCurrentThreadAsMain();

// Before this copy's image is unloaded, on the thread that attached.
// Idempotent.
void detachCurrentThreadAsMain();

// Stops the root run loop when an eacp copy runs it; a no-op under a foreign
// host.
void stopProcessRootLoop();

// Whether work handed to callAsync will run. False during app teardown.
bool isEventLoopRunning();

// Runs the app's one-time startup callback from the loop; on iOS, once the
// scene connects.
void scheduleStartup(const Callback& func);

// False on the web inside a browser-called handler, or without
// eacp-core-nested-pump.
bool canWaitForEventLoop();

// False on timeout. Main thread only, not from inside an event-loop callback.
// Where canWaitForEventLoop() is false it makes one pass over the queue.
bool runEventLoopUntil(const std::function<bool()>& ready,
                       Time::MS timeout,
                       Time::MS slice = Time::MS {20});

// Runs, in order, the callAsync work posted before the call; needs no running
// loop. Main thread only, not from inside an event-loop callback; false on
// timeout. Where canWaitForEventLoop() is false it makes one pass.
bool flushMessageThread(Time::MS timeout = Time::MS {10000});
} // namespace eacp::Threads
