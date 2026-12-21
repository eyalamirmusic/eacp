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

void callOnMessageThread(const Callback& func)
{
    if (isMainThread())
        func();
    else
        callAsync(func);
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