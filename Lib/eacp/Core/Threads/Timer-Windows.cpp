#include "../Utils/WinInclude.h"

#include "Timer.h"
#include "../Utils/Singleton.h"
#include "ThreadUtils-Windows.h"

#include <cassert>
#include <unordered_map>

namespace eacp::Threads
{

struct Timer::Native
{
    Native(const Callback& cbToUse, double intervalSec)
        : cb(cbToUse)
    {
        assertMainThread();
        assert(intervalSec > 0 && "Timer interval must be positive");

        auto periodMs = static_cast<UINT>(intervalSec * 1000.0);

        if (periodMs == 0)
            periodMs = 1;

        id = SetTimer(nullptr, 0, periodMs, &Native::tick);

        if (id != 0)
            liveTimers()[id] = this;
    }

    ~Native()
    {
        assertMainThread();

        if (id != 0)
        {
            KillTimer(nullptr, id);
            liveTimers().erase(id);
            id = 0;
        }
    }

    Native(const Native&) = delete;
    Native& operator=(const Native&) = delete;

    static void stopAll()
    {
        auto& timers = liveTimers();

        for (auto& [timerId, native]: timers)
        {
            KillTimer(nullptr, timerId);
            native->id = 0;
        }

        timers.clear();
    }

private:
    using Registry = std::unordered_map<UINT_PTR, Native*>;

    static Registry& liveTimers() { return Singleton::getImmortal<Registry>(); }

    static void CALLBACK tick(HWND, UINT, UINT_PTR timerId, DWORD)
    {
        auto& timers = liveTimers();
        auto entry = timers.find(timerId);

        if (entry != timers.end())
            entry->second->cb();
    }

    Callback cb;
    UINT_PTR id = 0;
};

void stopLiveTimers()
{
    Timer::Native::stopAll();
}

Timer::Timer(const Callback& cbToUse, Time::MS interval)
    : callback(cbToUse)
    , impl(cbToUse, (double) interval.count / 1000.0)
{
}

Timer::Timer(const Callback& cbToUse, int intervalHz)
    : callback(cbToUse)
    , impl(cbToUse, 1.0 / (double) intervalHz)
{
}

} // namespace eacp::Threads
