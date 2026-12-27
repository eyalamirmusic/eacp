#include "EventLoop.h"
#include "CallAfter.h"
#include "Mutex.h"
#include "Thread.h"
#include "../Utils/Singleton.h"
#include "../Utils/Time.h"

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

            if (stopping)
                return;

            pending.emplace(Time::Instant::now() + delay, std::move(func));

            if (!worker.isJoinable())
            {
                running = true;
                worker.start([this] { run(); });
            }
        }

        wake.notifyAll();
    }

    // A callback's destructor may call schedule(), so none is destroyed under
    // the mutex, and what it schedules while stopping is dropped too.
    void stop()
    {
        auto dropped = std::multimap<Time::Instant, Callback> {};

        {
            auto lock = ScopedLock(mutex);
            stopping = true;
            running = false;
            dropped.swap(pending);
        }

        wake.notifyAll();

        worker.join();
        dropped.clear();

        auto lock = ScopedLock(mutex);
        stopping = false;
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
                wake.waitUntil(lock, pending.begin()->first);

            dispatchDue(lock);
        }
    }

    void dispatchDue(ScopedLock& lock)
    {
        auto now = Time::Instant::now();

        while (running && !pending.empty() && pending.begin()->first <= now)
        {
            auto due = pending.extract(pending.begin());

            lock.unlock();
            callAsync(due.mapped());
            due = {};
            lock.lock();
        }
    }

    std::multimap<Time::Instant, Callback> pending;
    bool running = false;
    bool stopping = false;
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
