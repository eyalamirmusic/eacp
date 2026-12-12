#include "EventLoop.h"
#include "ThreadUtils.h"
#include "../Utils/Singleton.h"

#include <memory>

namespace eacp::Threads
{
EventLoop& getEventLoop()
{
    return Singleton::get<EventLoop>();
}

void callAsync(const Callback& func)
{
    getEventLoop().call(func);
}

void runEventLoop(const Callback& func)
{
    scheduleStartup(func);
    getEventLoop().run();
}

bool runEventLoopFor(Time::MS timeout, const Callback& func)
{
    callAsync(func);
    return getEventLoop().runFor(timeout);
}

bool runEventLoopUntil(const std::function<bool()>& ready,
                       Time::MS timeout,
                       Time::MS slice)
{
    if (ready())
        return true;

    // A positive timeout would be refused, by throwing where the executable
    // has no nested pump: one pass over what is queued is all it can do.
    if (!canWaitForEventLoop())
    {
        runEventLoopFor(Time::MS {0});
        return ready();
    }

    auto deadline = Time::Deadline {timeout};

    while (!deadline.expired())
    {
        auto remaining = deadline.remaining();
        runEventLoopFor(slice < remaining ? slice : remaining);

        if (ready())
            return true;
    }

    return ready();
}

#if !defined(__EMSCRIPTEN__)
bool canWaitForEventLoop()
{
    return true;
}
#endif

// callAsync runs callbacks in the order they were posted on every platform, so
// once a marker posted now has run, so has everything posted before it.
bool flushMessageThread(Time::MS timeout)
{
    assertMainThread();

    auto markerRan = std::make_shared<bool>(false);
    callAsync([markerRan] { *markerRan = true; });

    if (!canWaitForEventLoop())
    {
        runEventLoopFor(Time::MS {0});
        return *markerRan;
    }

    return runEventLoopUntil(
        [&markerRan] { return *markerRan; }, timeout, Time::MS {1});
}
} // namespace eacp::Threads