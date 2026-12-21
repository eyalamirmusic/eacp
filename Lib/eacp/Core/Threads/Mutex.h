#pragma once

#include "../Utils/FixedSizeAny.h"
#include "../Utils/Instant.h"

namespace eacp::Time
{
struct MS;
}

namespace eacp::Threads
{
namespace Detail
{
inline constexpr auto mutexStorageSize = std::size_t {80};
inline constexpr auto recursiveMutexStorageSize = std::size_t {80};
inline constexpr auto conditionStorageSize = std::size_t {72};
inline constexpr auto mutexStorageAlignment = std::size_t {8};
} // namespace Detail

class Mutex
{
public:
    Mutex();

    void lock();
    void unlock();
    bool tryLock();

private:
    friend class ConditionVariable;

    FixedSizeAny<Detail::mutexStorageSize, Detail::mutexStorageAlignment> storage;
};

class RecursiveMutex
{
public:
    RecursiveMutex();

    void lock();
    void unlock();
    bool tryLock();

private:
    FixedSizeAny<Detail::recursiveMutexStorageSize, Detail::mutexStorageAlignment>
        storage;
};

// Locks on construction and unlocks on destruction if still held.
class ScopedLock
{
public:
    explicit ScopedLock(Mutex& mutexToUse);
    ~ScopedLock();

    ScopedLock(const ScopedLock&) = delete;
    ScopedLock& operator=(const ScopedLock&) = delete;

    void lock();
    void unlock();
    bool ownsLock() const;

    Mutex& mutex() const;

private:
    Mutex& target;
    bool owns = false;
};

class ScopedRecursiveLock
{
public:
    explicit ScopedRecursiveLock(RecursiveMutex& mutexToUse);
    ~ScopedRecursiveLock();

    ScopedRecursiveLock(const ScopedRecursiveLock&) = delete;
    ScopedRecursiveLock& operator=(const ScopedRecursiveLock&) = delete;

    void lock();
    void unlock();
    bool ownsLock() const;

    RecursiveMutex& mutex() const;

private:
    RecursiveMutex& target;
    bool owns = false;
};

// Waits with a ScopedLock that holds its mutex. Wakeups may be spurious.
class ConditionVariable
{
public:
    ConditionVariable();

    void notifyOne();
    void notifyAll();

    void wait(ScopedLock& lock);

    template <typename Predicate>
    void wait(ScopedLock& lock, Predicate pred)
    {
        while (!pred())
            wait(lock);
    }

    // False when the deadline passed. Any deadline, LLONG_MAX included, is
    // safe; one too far for the platform returns early as a spurious wakeup.
    bool waitUntil(ScopedLock& lock, Time::Instant deadline);

    template <typename Predicate>
    bool waitUntil(ScopedLock& lock, Time::Instant deadline, Predicate pred)
    {
        while (!pred())
        {
            if (!waitUntil(lock, deadline))
                return pred();
        }

        return true;
    }

    // False when the timeout passed.
    bool waitFor(ScopedLock& lock, Time::MS timeout);

    // pred() at the end; one deadline across every wakeup.
    template <typename Predicate>
    bool waitFor(ScopedLock& lock, const Time::MS& timeout, Predicate pred)
    {
        return waitUntil(lock, deadlineAfter(timeout), pred);
    }

private:
    static Time::Instant deadlineAfter(const Time::MS& timeout);

    FixedSizeAny<Detail::conditionStorageSize, Detail::mutexStorageAlignment>
        storage;
};
} // namespace eacp::Threads
