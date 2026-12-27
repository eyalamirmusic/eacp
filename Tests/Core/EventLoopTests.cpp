#include "Common.h"

#include <eacp/Core/Threads/CallAfter.h>

#include <array>
#include <chrono>
#include <memory>
#include <string>

using namespace nano;
using eacp::Threads::callAsync;
using eacp::Threads::runEventLoopUntil;

auto tReadyImmediatelyReturnsTrue = test("EventLoop/runUntil/readyImmediately") = []
{
    auto called = 0;
    auto ok = runEventLoopUntil(
        [&]
        {
            ++called;
            return true;
        },
        eacp::Time::MS {1000});

    check(ok);
    check(called == 1);
};

auto tCallAsyncFlipsPredicate =
    test("EventLoop/runUntil/callAsyncFlipsPredicate") = []
{
    auto flag = false;

    callAsync([&] { flag = true; });

    auto ok = runEventLoopUntil([&] { return flag; }, eacp::Time::MS {1000});

    check(ok);
    check(flag);
};

auto tTimeoutReturnsFalse = test("EventLoop/runUntil/timeoutReturnsFalse") = []
{
    auto flag = false;

    auto lowerBound = eacp::Time::Deadline {eacp::Time::MS {100}};
    auto upperBound = eacp::Time::Deadline {eacp::Time::MS {1000}};
    auto ok = runEventLoopUntil([&] { return flag; }, eacp::Time::MS {100});

    check(!ok);
    check(!flag);
    check(lowerBound.expired());
    check(!upperBound.expired());
};

auto tWorkerThreadFlipsPredicate =
    test("EventLoop/runUntil/workerThreadFlipsPredicate") = []
{
    if (!eacp::Platform::hasThreads())
        return;

    auto flag = false;
    auto worker = eacp::Threads::Thread(
        [&]
        {
            eacp::Time::sleepMS(50);
            callAsync([&] { flag = true; });
        });

    auto ok = runEventLoopUntil([&] { return flag; }, eacp::Time::MS {2000});
    worker.join();

    check(ok);
    check(flag);
};

using eacp::Threads::callAfter;
using eacp::Threads::isMainThread;

auto tCallAfterWaitsForTheDelay = test("EventLoop/callAfter/waitsForTheDelay") = []
{
    auto fired = false;

    auto lowerBound = eacp::Time::Deadline {eacp::Time::MS {150}};
    callAfter(eacp::Time::MS {150}, [&] { fired = true; });

    auto ok = runEventLoopUntil([&] { return fired; }, eacp::Time::MS {2000});

    check(ok);
    check(lowerBound.expired());
};

auto tCallAfterRunsOnMessageThread =
    test("EventLoop/callAfter/runsOnTheMessageThread") = []
{
    auto onMessageThread = false;
    auto fired = false;

    callAfter(eacp::Time::MS {10},
              [&]
              {
                  onMessageThread = isMainThread();
                  fired = true;
              });

    check(runEventLoopUntil([&] { return fired; }, eacp::Time::MS {2000}));
    check(onMessageThread);
};

auto tCallAfterZeroDelayIsCallAsync =
    test("EventLoop/callAfter/zeroDelayIsCallAsync") = []
{
    auto fired = false;
    callAfter(eacp::Time::MS {0}, [&] { fired = true; });

    check(runEventLoopUntil([&] { return fired; }, eacp::Time::MS {1000}));
};

// The reason callAfter exists: a rate limiter holds one deadline per bucket,
// and none of them may cost a thread of its own.
auto tCallAfterOrdersManyDeadlines =
    test("EventLoop/callAfter/ordersManyPendingDeadlines") = []
{
    using Clock = std::chrono::steady_clock;

    constexpr auto count = 64;
    auto order = EA::Vector<int>();
    auto earliest = std::array<Clock::time_point, count + 1> {};
    auto latest = earliest;

    // The delays run down while the calls take time, so on a busy machine a
    // shorter delay can still land after a longer one. Each deadline is only
    // known to lie between the clock before its call and the clock after it.
    for (auto i = count; i > 0; --i)
    {
        auto delay = std::chrono::milliseconds {i};
        earliest[i] = Clock::now() + delay;
        callAfter(eacp::Time::MS {i}, [&, i] { order.push_back(i); });
        latest[i] = Clock::now() + delay;
    }

    auto ok = runEventLoopUntil([&] { return order.size() == count; },
                                eacp::Time::MS {5000});

    check(ok);

    auto inDeadlineOrder = true;

    for (auto first = 0; first < (int) order.size(); ++first)
        for (auto then = first + 1; then < (int) order.size(); ++then)
            if (earliest[order[first]] > latest[order[then]])
                inDeadlineOrder = false;

    check(inDeadlineOrder, "a later deadline fired first");
};

auto tCallAfterNestsFromItsOwnCallback =
    test("EventLoop/callAfter/schedulesFromItsOwnCallback") = []
{
    auto ticks = 0;

    auto scheduleNext = [&](auto& self) -> void
    {
        if (++ticks < 5)
            callAfter(eacp::Time::MS {5}, [&] { self(self); });
    };

    callAfter(eacp::Time::MS {5}, [&] { scheduleNext(scheduleNext); });

    check(runEventLoopUntil([&] { return ticks == 5; }, eacp::Time::MS {5000}));
};

// The scheduler thread sleeps on the nearest deadline while stop() frees the
// entry holding it, which is what the static destructor does at exit. Under
// ASan this is a heap-use-after-free if the wait reads the deadline in place.
auto tCallAfterStopsWithADeadlinePending =
    test("EventLoop/callAfter/stopsWhileADeadlineIsPending") = []
{
    auto stale = false;
    callAfter(eacp::Time::MS {60000}, [&] { stale = true; });

    eacp::Time::sleepMS(50);
    eacp::Threads::stopCallAfterScheduler();

    auto fired = false;
    callAfter(eacp::Time::MS {5}, [&] { fired = true; });

    check(runEventLoopUntil([&] { return fired; }, eacp::Time::MS {2000}));
    check(!stale);
};

namespace
{
struct ReschedulingState
{
    bool reschedulesHere() const
    {
        return isMainThread() ? onMainThread.load() : onSchedulerThread.load();
    }

    std::atomic<bool> onMainThread {false};
    std::atomic<bool> onSchedulerThread {false};
    std::atomic<int> rescheduled {0};
    std::atomic<int> runs {0};
    std::atomic<int> rescheduledRuns {0};
};

// Every copy destroyed on a chosen thread calls callAfter, so whichever copy
// the scheduler destroys does, without racing the message thread for the last.
struct ReschedulesWhenDestroyed
{
    explicit ReschedulesWhenDestroyed(std::shared_ptr<ReschedulingState> stateToUse)
        : state(std::move(stateToUse))
    {
    }

    ReschedulesWhenDestroyed(const ReschedulesWhenDestroyed&) = default;

    ~ReschedulesWhenDestroyed()
    {
        if (!state->reschedulesHere())
            return;

        ++state->rescheduled;
        callAfter(eacp::Time::MS {5}, [held = state] { ++held->rescheduledRuns; });
    }

    void operator()() const { ++state->runs; }

    std::shared_ptr<ReschedulingState> state;
};
} // namespace

auto tCallAfterFromACapturesDestructor =
    test("EventLoop/callAfter/schedulesFromACapturesDestructor") = []
{
    if (!eacp::Platform::hasThreads())
        return;

    auto state = std::make_shared<ReschedulingState>();
    state->onSchedulerThread = true;

    callAfter(eacp::Time::MS {5}, ReschedulesWhenDestroyed {state});

    check(runEventLoopUntil(
        [&] { return state->runs > 0 && state->rescheduledRuns > 0; },
        eacp::Time::MS {2000}));
    check(state->runs == 1);
};

auto tCallAfterDropsWhatStoppingSchedules =
    test("EventLoop/callAfter/dropsWhatADestructorSchedulesDuringStop") = []
{
    if (!eacp::Platform::hasThreads())
        return;

    auto state = std::make_shared<ReschedulingState>();
    callAfter(eacp::Time::MS {60000}, ReschedulesWhenDestroyed {state});

    state->onMainThread = true;
    eacp::Threads::stopCallAfterScheduler();
    state->onMainThread = false;

    check(state->rescheduled > 0);

    auto fired = false;
    callAfter(eacp::Time::MS {50}, [&] { fired = true; });

    check(runEventLoopUntil([&] { return fired; }, eacp::Time::MS {2000}));
    check(state->runs == 0);
    check(state->rescheduledRuns == 0);
};

namespace
{
struct MessageFlood
{
    bool stop = false;
    bool finished = false;
    eacp::Time::Deadline giveUp {eacp::Time::MS {3000}};
};

void keepFlooding(const std::shared_ptr<MessageFlood>& flood)
{
    if (flood->stop || flood->giveUp.expired())
    {
        flood->finished = true;
        return;
    }

    callAsync([flood] { keepFlooding(flood); });
}
} // namespace

auto tRunForReturnsWhileMessagesKeepArriving =
    test("EventLoop/runFor/returnsOnTimeWhileMessagesKeepArriving") = []
{
    auto flood = std::make_shared<MessageFlood>();
    callAsync([flood] { keepFlooding(flood); });

    auto stopwatch = eacp::Time::Stopwatch {};
    eacp::Threads::getEventLoop().runFor(eacp::Time::MS {100});
    auto elapsed = stopwatch.elapsedMilliseconds();

    flood->stop = true;
    check(runEventLoopUntil([&] { return flood->finished; }, eacp::Time::MS {5000}));

    check(elapsed < 1000,
          eacp::Strings::format("runFor(100 ms) returned after {} ms", elapsed));
};

using eacp::Threads::flushMessageThread;
using eacp::Threads::runEventLoopFor;

namespace
{
using CallOrder = std::shared_ptr<EA::Vector<int>>;

void postNumbered(const CallOrder& order, int first, int count)
{
    for (auto i = first; i < first + count; ++i)
        callAsync([order, i] { order->push_back(i); });
}

bool isNumberedFromZero(const EA::Vector<int>& order, int count)
{
    if ((int) order.size() != count)
        return false;

    for (auto i = 0; i < count; ++i)
        if (order[i] != i)
            return false;

    return true;
}
} // namespace

auto tFlushRunsEarlierCallbacksInOrder =
    test("EventLoop/flush/runsEveryEarlierCallbackInOrder") = []
{
    constexpr auto count = 200;
    auto order = std::make_shared<EA::Vector<int>>();

    postNumbered(order, 0, count);

    check(flushMessageThread());
    check(isNumberedFromZero(*order, count));
};

auto tFlushRunsCallbacksPostedFromAWorker =
    test("EventLoop/flush/runsCallbacksPostedFromAWorker") = []
{
    if (!eacp::Platform::hasThreads())
        return;

    constexpr auto count = 200;
    auto order = std::make_shared<EA::Vector<int>>();

    auto worker = eacp::Threads::Thread([order] { postNumbered(order, 0, count); });
    worker.join();

    check(flushMessageThread());
    check(isNumberedFromZero(*order, count));
};

auto tFlushWithNothingQueuedReturnsTrue =
    test("EventLoop/flush/returnsTrueWithNothingQueued") = []
{ check(flushMessageThread()); };

namespace
{
struct EndlessRepost
{
    bool stop = false;
    bool stopped = false;
    int runs = 0;
};

void repostUntilStopped(const std::shared_ptr<EndlessRepost>& chain)
{
    ++chain->runs;

    if (chain->stop)
    {
        chain->stopped = true;
        return;
    }

    callAsync([chain] { repostUntilStopped(chain); });
}
} // namespace

auto tFlushIgnoresCallbacksPostedDuringIt =
    test("EventLoop/flush/returnsWhileACallbackKeepsReposting") = []
{
    auto chain = std::make_shared<EndlessRepost>();
    callAsync([chain] { repostUntilStopped(chain); });

    auto flushed = flushMessageThread();
    auto runsWhenFlushed = chain->runs;

    chain->stop = true;
    check(runEventLoopUntil([&] { return chain->stopped; }, eacp::Time::MS {5000}));

    check(flushed);
    check(runsWhenFlushed >= 1);
};

namespace
{
bool runForRunsACallbackQueuedBefore(eacp::Time::MS timeout)
{
    auto ran = std::make_shared<bool>(false);
    callAsync([ran] { *ran = true; });

    runEventLoopFor(timeout);

    auto ranInTime = *ran;
    flushMessageThread();
    return ranInTime;
}

int countShortRunForMisses(eacp::Time::MS timeout)
{
    constexpr auto repeats = 50;
    auto misses = 0;

    for (auto i = 0; i < repeats; ++i)
        if (!runForRunsACallbackQueuedBefore(timeout))
            ++misses;

    return misses;
}
} // namespace

auto tRunForZeroRunsQueuedCallbacks =
    test("EventLoop/runFor/zeroTimeoutRunsACallbackQueuedBefore") = []
{
    auto misses = countShortRunForMisses(eacp::Time::MS {0});
    check(misses == 0, eacp::Strings::format("{} of 50 callbacks skipped", misses));
};

auto tRunForOneMsRunsQueuedCallbacks =
    test("EventLoop/runFor/oneMillisecondRunsACallbackQueuedBefore") = []
{
    auto misses = countShortRunForMisses(eacp::Time::MS {1});
    check(misses == 0, eacp::Strings::format("{} of 50 callbacks skipped", misses));
};

// With no run() to take it, a quit that stopped a nested pump must not stay
// behind to stop the next one, or (on Windows) starve its timers.
auto tQuitInsideRunForLeavesLaterPumpsAlone =
    test("EventLoop/runFor/quitWithNoRootLoopLeavesLaterPumpsAlone") = []
{
    if (!eacp::Threads::canWaitForEventLoop())
        return;

    using eacp::Threads::getEventLoop;
    using eacp::Threads::runEventLoopFor;

    auto stopped =
        runEventLoopFor(eacp::Time::MS {2000}, [] { getEventLoop().quit(); });

    auto ticks = 0;
    auto timer = eacp::Threads::Timer {[&] { ++ticks; }, eacp::Time::MS {10}};

    check(stopped);
    check(!runEventLoopFor(eacp::Time::MS {200}));
    check(ticks > 0);
};
