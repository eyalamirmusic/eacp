#include "Common.h"
#include "../Gate.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Thread.h>

#include <atomic>
#include <chrono>
#include <vector>

using namespace nano;

namespace MutexTests
{
using namespace eacp;
using namespace eacp::Threads;

constexpr auto contendingThreads = 4;
constexpr auto incrementsPerThread = 20000;

long long elapsedMillisecondsSince(std::chrono::steady_clock::time_point start)
{
    auto elapsed = std::chrono::steady_clock::now() - start;
    return std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
}

template <typename Work>
void runOnThreads(int count, Work work)
{
    auto threads = std::vector<Thread> {};

    for (auto i = 0; i < count; ++i)
        threads.emplace_back(work);

    for (auto& thread: threads)
        thread.join();
}

template <typename MutexType, typename LockType>
int countUnderContention(MutexType& mutex)
{
    auto counter = 0;

    runOnThreads(contendingThreads,
                 [&]
                 {
                     for (auto i = 0; i < incrementsPerThread; ++i)
                     {
                         auto lock = LockType(mutex);
                         counter = counter + 1;
                     }
                 });

    return counter;
}

bool tryLockFromAnotherThread(Mutex& mutex)
{
    auto took = false;

    runOnThreads(1,
                 [&]
                 {
                     took = mutex.tryLock();

                     if (took)
                         mutex.unlock();
                 });

    return took;
}

auto tExcludes = test("Mutex/excludesUnderContention") = []
{
    auto mutex = Mutex {};
    check(countUnderContention<Mutex, ScopedLock>(mutex)
          == contendingThreads * incrementsPerThread);
};

auto tTryLock = test("Mutex/tryLockFailsWhileHeldElsewhere") = []
{
    auto mutex = Mutex {};

    mutex.lock();
    check(!tryLockFromAnotherThread(mutex));
    mutex.unlock();

    check(tryLockFromAnotherThread(mutex));

    check(mutex.tryLock());
    mutex.unlock();
};

auto tScopedLock = test("Mutex/scopedLockUnlocksAndRelocks") = []
{
    auto mutex = Mutex {};

    {
        auto lock = ScopedLock(mutex);
        check(lock.ownsLock());
        check(&lock.mutex() == &mutex);
        check(!tryLockFromAnotherThread(mutex));

        lock.unlock();
        check(!lock.ownsLock());
        check(tryLockFromAnotherThread(mutex));

        lock.lock();
        check(lock.ownsLock());
        check(!tryLockFromAnotherThread(mutex));
    }

    check(tryLockFromAnotherThread(mutex));
};

auto tScopedLockReleased = test("Mutex/scopedLockLeftUnlockedStaysUnlocked") = []
{
    auto mutex = Mutex {};

    {
        auto lock = ScopedLock(mutex);
        lock.unlock();
    }

    check(mutex.tryLock());
    mutex.unlock();
};

auto tRecursive = test("Mutex/recursiveMutexReentersOnItsThread") = []
{
    auto mutex = RecursiveMutex {};

    mutex.lock();
    mutex.lock();
    check(mutex.tryLock());

    auto otherTook = true;
    runOnThreads(1, [&] { otherTook = mutex.tryLock(); });
    check(!otherTook);

    mutex.unlock();
    mutex.unlock();

    runOnThreads(1, [&] { otherTook = mutex.tryLock(); });
    check(!otherTook);

    mutex.unlock();

    runOnThreads(1,
                 [&]
                 {
                     otherTook = mutex.tryLock();

                     if (otherTook)
                         mutex.unlock();
                 });
    check(otherTook);
};

auto tRecursiveExcludes = test("Mutex/recursiveMutexExcludesUnderContention") = []
{
    auto mutex = RecursiveMutex {};

    check(countUnderContention<RecursiveMutex, ScopedRecursiveLock>(mutex)
          == contendingThreads * incrementsPerThread);

    {
        auto outer = ScopedRecursiveLock(mutex);
        auto inner = ScopedRecursiveLock(mutex);
        check(inner.ownsLock());
        check(&inner.mutex() == &mutex);
    }

    check(mutex.tryLock());
    mutex.unlock();
};

auto tWaitNotifyOne = test("ConditionVariable/notifyOneWakesAWaiter") = []
{
    auto mutex = Mutex {};
    auto condition = ConditionVariable {};
    auto ready = false;
    auto woke = false;

    auto waiter = Thread {[&]
                          {
                              auto lock = ScopedLock(mutex);
                              condition.wait(lock, [&] { return ready; });
                              woke = true;
                          }};

    {
        auto lock = ScopedLock(mutex);
        ready = true;
    }

    condition.notifyOne();
    waiter.join();

    check(woke);
};

auto tWaitNotifyAll = test("ConditionVariable/notifyAllWakesEveryWaiter") = []
{
    auto mutex = Mutex {};
    auto condition = ConditionVariable {};
    auto waiting = 0;
    auto released = false;
    auto woke = std::atomic<int> {0};
    auto allWaiting = Gate {};

    auto threads = std::vector<Thread> {};

    for (auto i = 0; i < contendingThreads; ++i)
    {
        threads.emplace_back(
            [&]
            {
                auto lock = ScopedLock(mutex);

                if (++waiting == contendingThreads)
                    allWaiting.open();

                while (!released)
                    condition.wait(lock);

                ++woke;
            });
    }

    check(allWaiting.wait());

    {
        auto lock = ScopedLock(mutex);
        released = true;
    }

    condition.notifyAll();

    for (auto& thread: threads)
        thread.join();

    check(woke == contendingThreads);
};

auto tWaitForTimesOut = test("ConditionVariable/waitForTimesOut") = []
{
    auto mutex = Mutex {};
    auto condition = ConditionVariable {};
    auto lock = ScopedLock(mutex);
    auto start = std::chrono::steady_clock::now();

    auto timedOut = false;

    while (!timedOut && elapsedMillisecondsSince(start) < 1000)
        timedOut = !condition.waitFor(lock, Time::MS {20});

    check(timedOut);
    check(elapsedMillisecondsSince(start) >= 20);
    check(lock.ownsLock());
};

auto tWaitForNotified = test("ConditionVariable/waitForReturnsTrueWhenNotified") = []
{
    auto mutex = Mutex {};
    auto condition = ConditionVariable {};
    auto notified = false;
    auto lock = ScopedLock(mutex);

    auto notifier = Thread {[&]
                            {
                                auto notifierLock = ScopedLock(mutex);
                                notified = true;
                                condition.notifyOne();
                            }};

    auto woken = true;

    while (!notified && woken)
        woken = condition.waitFor(lock, threadTestBound);

    lock.unlock();
    notifier.join();

    check(woken);
    check(notified);
};

auto tPredicateTimesOut = test("ConditionVariable/waitForPredicateTimesOut") = []
{
    auto mutex = Mutex {};
    auto condition = ConditionVariable {};
    auto lock = ScopedLock(mutex);
    auto start = std::chrono::steady_clock::now();

    check(!condition.waitFor(lock, Time::MS {30}, [] { return false; }));

    auto elapsed = elapsedMillisecondsSince(start);
    check(elapsed >= 30);
    check(elapsed < 5000);
};

// Spurious-looking wakeups that leave the predicate false must not restart the
// timeout: one deadline covers every wakeup.
auto tPredicateDeadline =
    test("ConditionVariable/waitForPredicateKeepsOneDeadline") = []
{
    auto mutex = Mutex {};
    auto condition = ConditionVariable {};
    auto stop = std::atomic<bool> {false};

    auto nudger = Thread {[&]
                          {
                              while (!stop)
                              {
                                  condition.notifyAll();
                                  Time::sleep(Time::MS {2});
                              }
                          }};

    auto start = std::chrono::steady_clock::now();

    {
        auto lock = ScopedLock(mutex);
        check(!condition.waitFor(lock, Time::MS {100}, [] { return false; }));
    }

    auto elapsed = elapsedMillisecondsSince(start);
    stop = true;
    nudger.join();

    check(elapsed >= 100);
    check(elapsed < 5000);
};

auto tPredicateSatisfied =
    test("ConditionVariable/waitForPredicateReturnsTrueWhenSatisfied") = []
{
    auto mutex = Mutex {};
    auto condition = ConditionVariable {};
    auto ready = false;

    auto setter = Thread {[&]
                          {
                              Time::sleep(Time::MS {10});
                              {
                                  auto lock = ScopedLock(mutex);
                                  ready = true;
                              }
                              condition.notifyOne();
                          }};

    auto satisfied = false;

    {
        auto lock = ScopedLock(mutex);
        satisfied = condition.waitFor(lock, threadTestBound, [&] { return ready; });
    }

    setter.join();
    check(satisfied);
};

auto tPredicateAlreadyTrue =
    test("ConditionVariable/waitForPredicateAlreadyTrueDoesNotWait") = []
{
    auto mutex = Mutex {};
    auto condition = ConditionVariable {};
    auto lock = ScopedLock(mutex);

    check(condition.waitFor(lock, Time::MS {0}, [] { return true; }));
    check(!condition.waitFor(lock, Time::MS {0}, [] { return false; }));
    check(!condition.waitFor(lock, Time::MS {-5}));
};

auto tWaitUntilPast = test("ConditionVariable/waitUntilAPastDeadlineReturns") = []
{
    auto mutex = Mutex {};
    auto condition = ConditionVariable {};
    auto lock = ScopedLock(mutex);
    auto past = SteadyDeadline {SteadyDeadline::now().nanoseconds - 1'000'000};

    check(!condition.waitUntil(lock, past));
    check(SteadyDeadline::after(Time::MS {1}).nanoseconds
          > SteadyDeadline::now().nanoseconds);
};

auto tFromTimePoint = test("ConditionVariable/steadyDeadlineFromATimePoint") = []
{
    auto before = SteadyDeadline::now().nanoseconds;
    auto fromChrono = SteadyDeadline::from(std::chrono::steady_clock::now());
    auto after = SteadyDeadline::now().nanoseconds;

    check(fromChrono.nanoseconds >= before);
    check(fromChrono.nanoseconds <= after);
};

auto tFarDeadline = test("ConditionVariable/waitUntilAFarDeadlineIsSafe") = []
{
    auto mutex = Mutex {};
    auto condition = ConditionVariable {};
    auto done = false;

    auto setter = Thread {[&]
                          {
                              Time::sleep(Time::MS {10});
                              {
                                  auto lock = ScopedLock(mutex);
                                  done = true;
                              }
                              condition.notifyAll();
                          }};

    auto farthest = SteadyDeadline {0x7fffffffffffffffLL};
    auto satisfied = false;

    {
        auto lock = ScopedLock(mutex);
        satisfied = condition.waitUntil(lock, farthest, [&] { return done; });
    }

    setter.join();
    check(satisfied);
};
} // namespace MutexTests
