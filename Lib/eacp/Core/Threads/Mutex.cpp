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

constexpr auto longestMutexWait = std::int64_t {1'000'000'000'000'000'000};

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

bool ConditionVariable::waitUntil(ScopedLock& lock, Time::Instant deadline)
{
    assert(lock.ownsLock());

    auto now = Time::Instant::now();

    if (deadline <= now)
        return false;

    auto remaining = std::min((deadline - now).count, longestMutexWait);
    auto adopted = AdoptedMutexLock(lock.mutex().storage.get<std::mutex>());
    auto status = storage.get<std::condition_variable>().wait_for(
        adopted.lock, std::chrono::nanoseconds {remaining});

    return status == std::cv_status::no_timeout || Time::Instant::now() < deadline;
}

bool ConditionVariable::waitFor(ScopedLock& lock, Time::MS timeout)
{
    return waitUntil(lock, deadlineAfter(timeout));
}

Time::Instant ConditionVariable::deadlineAfter(const Time::MS& timeout)
{
    return Time::Instant::now() + timeout;
}
} // namespace eacp::Threads
