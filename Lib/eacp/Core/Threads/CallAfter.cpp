#include "EventLoop.h"
#include "CallAfter.h"
#include "Mutex.h"
#include "Thread.h"
#include "../Utils/Singleton.h"

#include <map>

namespace eacp::Threads
{
namespace
{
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

            if (!worker.isJoinable())
            {
                running = true;
                worker.start([this] { run(); });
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

            lock.unlock();
            callAsync(func);
            lock.lock();
        }
    }

    // Keyed by SteadyDeadline nanoseconds.
    std::multimap<long long, Callback> pending;
    bool running = false;
    Mutex mutex;
    ConditionVariable wake;
    Thread worker {{.name = "EACP CallAfter"}};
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
