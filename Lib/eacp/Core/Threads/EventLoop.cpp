#include "EventLoop.h"
#include "../Utils/Singleton.h"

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

    auto deadline = Time::Deadline {timeout};

    while (!deadline.expired())
    {
        auto remaining = deadline.remaining();
        runEventLoopFor(slice < remaining ? slice : remaining);

        if (ready())
            return true;

        if (!canWaitForEventLoop())
            return false;
    }

    return ready();
}

#if !defined(__EMSCRIPTEN__)
bool canWaitForEventLoop()
{
    return true;
}
#endif
} // namespace eacp::Threads