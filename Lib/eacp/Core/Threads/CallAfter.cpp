#include "EventLoop.h"
#include "CallAfter.h"
#include "Mutex.h"
#include "../Utils/Singleton.h"

#include <map>
#include <thread>

namespace eacp::Threads
{
namespace
{
// One thread waits on the nearest deadline for every pending callback, so the
// cost of scheduling is a map entry rather than a sleeping thread. Firing is
// still a callAsync, which is what puts the callback on the message thread.
//
// The thread starts with the first callback and stop() joins it again, so a
// hosted copy can be left with no thread of its own before its image unloads;
// the next schedule starts another.
class CallAfterScheduler
{
public:
    CallAfterScheduler() = default;

    ~CallAfterScheduler() { stop(); }

    CallAfterScheduler(const CallAfterScheduler&) = delete;
    CallAfterScheduler& operator=(const CallAfterScheduler&) = delete;

    void schedule(Time::MS delay, Callback func)
    {
        {
            auto lock = ScopedLock(mutex);
            pending.emplace(SteadyDeadline::after(delay).nanoseconds,
                            std::move(func));

            if (!worker.joinable())
            {
                running = true;
                worker = std::thread([this] { run(); });
            }
        }

        wake.notifyAll();
    }

    void stop()
    {
        {
            auto lock = ScopedLock(mutex);
            running = false;
            pending.clear();
        }

        wake.notifyAll();

        if (worker.joinable())
            worker.join();
    }

private:
    void run()
    {
        auto lock = ScopedLock(mutex);

        while (running)
        {
            if (pending.empty())
                wake.wait(lock);
            else
                wake.waitUntil(lock, SteadyDeadline {pending.begin()->first});

            dispatchDue(lock);
        }
    }

    void dispatchDue(ScopedLock& lock)
    {
        auto now = SteadyDeadline::now().nanoseconds;

        while (running && !pending.empty() && pending.begin()->first <= now)
        {
            auto func = std::move(pending.begin()->second);
            pending.erase(pending.begin());

            // Unlocked across the hand-off so a callback that schedules
            // another one does not deadlock on the way in.
            lock.unlock();
            callAsync(func);
            lock.lock();
        }
    }

    // SteadyDeadline nanoseconds; multi, because two callbacks can share a
    // deadline to the nanosecond.
    std::multimap<long long, Callback> pending;
    bool running = false;
    Mutex mutex;
    ConditionVariable wake;
    std::thread worker;
};
} // namespace

void callAfter(Time::MS delay, Callback func)
{
    if (delay.count <= 0)
    {
        callAsync(func);
        return;
    }

    Singleton::get<CallAfterScheduler>().schedule(delay, std::move(func));
}

void stopCallAfterScheduler()
{
    Singleton::get<CallAfterScheduler>().stop();
}
} // namespace eacp::Threads
