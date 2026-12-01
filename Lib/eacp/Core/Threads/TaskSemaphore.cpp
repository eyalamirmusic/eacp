#include "TaskSemaphore.h"

namespace eacp::Threads
{
void BinarySemaphore::release()
{
    auto lock = ScopedLock(mtx);
    count = true;
    cv.notifyOne();
}

void BinarySemaphore::acquire()
{
    auto lock = ScopedLock(mtx);
    cv.wait(lock, [this] { return count; });
    count = false;
}

bool BinarySemaphore::tryAcquireFor(Time::MS timeout)
{
    auto lock = ScopedLock(mtx);

    if (!cv.waitFor(lock, timeout, [this] { return count; }))
        return false;

    count = false;
    return true;
}

void TaskSemaphore::signal()
{
    semaphore.release();
}

void TaskSemaphore::wait()
{
    semaphore.acquire();
}

bool TaskSemaphore::waitFor(Time::MS timeout)
{
    return semaphore.tryAcquireFor(timeout);
}
} // namespace eacp::Threads
