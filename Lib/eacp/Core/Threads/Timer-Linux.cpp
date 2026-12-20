#include "Timer.h"
#include "AsyncScope.h"
#include "EventLoop.h"
#include "Mutex.h"
#include "Thread.h"
#include "ThreadUtils.h"

#include <memory>

namespace eacp::Threads
{

struct Timer::Native
{
    Native(const Callback& cbToUse, double intervalSec)
        : callback(std::make_shared<Callback>(cbToUse))
        , periodNanoseconds(static_cast<long long>(intervalSec * 1e9))
    {
        assertMainThread();
        assert(intervalSec > 0 && "Timer interval must be positive");

        running = true;
        worker.start([this] { tick(); });
    }

    ~Native()
    {
        assertMainThread();
        {
            auto lock = ScopedLock(mutex);
            running = false;
        }
        cv.notifyAll();
        worker.join();
    }

    void tick()
    {
        while (true)
        {
            auto lock = ScopedLock(mutex);
            auto deadline =
                Time::Instant {Time::Instant::now().nanoseconds + periodNanoseconds};
            cv.waitUntil(lock, deadline, [this] { return !running; });
            if (!running)
                return;
            lock.unlock();
            async.call([held = callback] { (*held)(); });
        }
    }

    std::shared_ptr<Callback> callback;
    AsyncScope async;
    long long periodNanoseconds;
    bool running = false;
    Mutex mutex;
    ConditionVariable cv;
    Thread worker {{.name = "EACP Timer"}};
};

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
