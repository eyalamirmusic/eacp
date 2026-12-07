#include "Mutex.h"
#include "../Utils/Time.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace eacp::Threads
{
namespace
{
template <typename Native, std::size_t Size>
constexpr bool fitsMutexStorage()
{
    return sizeof(Native) <= Size
           && alignof(Native) <= Detail::mutexStorageAlignment;
}

static_assert(fitsMutexStorage<std::mutex, Detail::mutexStorageSize>());
static_assert(
    fitsMutexStorage<std::recursive_mutex, Detail::recursiveMutexStorageSize>());
static_assert(
    fitsMutexStorage<std::condition_variable, Detail::conditionStorageSize>());

// About 31 years: far enough to mean "forever" without overflowing the
// nanosecond count.
constexpr auto longestMutexTimeout = std::int64_t {1'000'000'000'000};
constexpr auto longestMutexWait = 1'000'000'000'000'000'000LL;

// Hands a ScopedLock's held mutex to the standard wait and takes it back, so
// the ScopedLock still owns it afterwards.
class AdoptedMutexLock
{
public:
    explicit AdoptedMutexLock(std::mutex& mutex)
        : lock(mutex, std::adopt_lock)
    {
    }

    ~AdoptedMutexLock() { lock.release(); }

    AdoptedMutexLock(const AdoptedMutexLock&) = delete;
    AdoptedMutexLock& operator=(const AdoptedMutexLock&) = delete;

    std::unique_lock<std::mutex> lock;
};
} // namespace

Mutex::Mutex()
{
    storage.emplace<std::mutex>();
}

void Mutex::lock()
{
    storage.get<std::mutex>().lock();
}

void Mutex::unlock()
{
    storage.get<std::mutex>().unlock();
}

bool Mutex::tryLock()
{
    return storage.get<std::mutex>().try_lock();
}

RecursiveMutex::RecursiveMutex()
{
    storage.emplace<std::recursive_mutex>();
}

void RecursiveMutex::lock()
{
    storage.get<std::recursive_mutex>().lock();
}

void RecursiveMutex::unlock()
{
    storage.get<std::recursive_mutex>().unlock();
}

bool RecursiveMutex::tryLock()
{
    return storage.get<std::recursive_mutex>().try_lock();
}

ScopedLock::ScopedLock(Mutex& mutexToUse)
    : target(mutexToUse)
{
    lock();
}

ScopedLock::~ScopedLock()
{
    if (owns)
        target.unlock();
}

void ScopedLock::lock()
{
    target.lock();
    owns = true;
}

void ScopedLock::unlock()
{
    owns = false;
    target.unlock();
}

bool ScopedLock::ownsLock() const
{
    return owns;
}

Mutex& ScopedLock::mutex() const
{
    return target;
}

ScopedRecursiveLock::ScopedRecursiveLock(RecursiveMutex& mutexToUse)
    : target(mutexToUse)
{
    lock();
}

ScopedRecursiveLock::~ScopedRecursiveLock()
{
    if (owns)
        target.unlock();
}

void ScopedRecursiveLock::lock()
{
    target.lock();
    owns = true;
}

void ScopedRecursiveLock::unlock()
{
    owns = false;
    target.unlock();
}

bool ScopedRecursiveLock::ownsLock() const
{
    return owns;
}

RecursiveMutex& ScopedRecursiveLock::mutex() const
{
    return target;
}

SteadyDeadline SteadyDeadline::now()
{
    auto sinceEpoch = std::chrono::steady_clock::now().time_since_epoch();
    return {
        std::chrono::duration_cast<std::chrono::nanoseconds>(sinceEpoch).count()};
}

SteadyDeadline SteadyDeadline::after(const Time::MS& timeout)
{
    auto milliseconds =
        std::clamp(timeout.count, std::int64_t {0}, longestMutexTimeout);
    return {now().nanoseconds + milliseconds * 1'000'000};
}

ConditionVariable::ConditionVariable()
{
    storage.emplace<std::condition_variable>();
}

void ConditionVariable::notifyOne()
{
    storage.get<std::condition_variable>().notify_one();
}

void ConditionVariable::notifyAll()
{
    storage.get<std::condition_variable>().notify_all();
}

void ConditionVariable::wait(ScopedLock& lock)
{
    assert(lock.ownsLock());

    auto adopted = AdoptedMutexLock(lock.mutex().storage.get<std::mutex>());
    storage.get<std::condition_variable>().wait(adopted.lock);
}

bool ConditionVariable::waitUntil(ScopedLock& lock, SteadyDeadline deadline)
{
    assert(lock.ownsLock());

    auto now = SteadyDeadline::now().nanoseconds;

    if (deadline.nanoseconds <= now)
        return false;

    auto remaining = std::min(deadline.nanoseconds - now, longestMutexWait);
    auto adopted = AdoptedMutexLock(lock.mutex().storage.get<std::mutex>());
    auto status = storage.get<std::condition_variable>().wait_for(
        adopted.lock, std::chrono::nanoseconds {remaining});

    return status == std::cv_status::no_timeout
           || SteadyDeadline::now().nanoseconds < deadline.nanoseconds;
}

bool ConditionVariable::waitFor(ScopedLock& lock, Time::MS timeout)
{
    return waitUntil(lock, SteadyDeadline::after(timeout));
}
} // namespace eacp::Threads
