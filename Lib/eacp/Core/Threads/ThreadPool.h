#pragma once

#include "Thread.h"
#include "../Utils/Range.h"

namespace eacp::Threads
{
struct ThreadPoolOptions
{
    // 0 is ThreadPool::defaultThreadCount(), one per logical core.
    int threadCount = 0;

    // Each thread takes these, with " <index>" appended to the name.
    ThreadOptions thread {.name = "EACP Pool"};
};

struct PoolTask
{
    Callback work = [] {};
    Callback onMainThread = [] {};

    // Runs on the main thread instead of both when cancelled before starting.
    Callback onCancelled = [] {};
};

// Threads start lazily, one per submit that finds none idle, up to threadCount.
// A task is outstanding until its work returned and its main-thread callback
// ran or was dropped; a wait on the main thread delivers those callbacks itself.
class ThreadPool
{
public:
    ThreadPool();
    explicit ThreadPool(const ThreadPoolOptions& optionsToUse);
    ~ThreadPool();

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    // Stopped after the app's normal shutdown callbacks, restart() included:
    // queued work is dropped, running work finishes, and it is usable again.
    static ThreadPool& shared();
    static int defaultThreadCount();

    // False when the pool is stopping: the task is dropped and nothing runs.
    bool submit(Callback work);
    bool submit(PoolTask task);

    int cancelPending();

    // Not from inside a task of this pool: asserts, and the timed form returns
    // false.
    void waitUntilIdle();
    bool waitUntilIdleFor(Time::MS timeout);
    bool isIdle() const;

    // Cancels what is queued without callbacks, joins the threads and drops
    // undelivered main-thread callbacks; the pool accepts work again after.
    void stop();

    int threadCount() const;
    int startedThreadCount() const;
    [[nodiscard]] int realtimeThreadCount() const;
    bool isPoolThread() const;
    const ThreadPoolOptions& options() const;

    struct State;

private:
    friend class TaskGroup;

    std::shared_ptr<State> state;
};

// A wait on a thread of the pool runs the group's queued tasks meanwhile.
// Destruction cancels what has not started, waits for what is running and
// drops the group's undelivered main-thread callbacks.
class TaskGroup
{
public:
    TaskGroup();
    explicit TaskGroup(ThreadPool& poolToUse);
    ~TaskGroup();

    TaskGroup(const TaskGroup&) = delete;
    TaskGroup& operator=(const TaskGroup&) = delete;

    bool submit(Callback work);
    bool submit(PoolTask task);

    int cancelPending();
    void wait();
    bool waitFor(Time::MS timeout);
    bool isIdle() const;

    struct Tag;

private:
    ThreadPool& pool;
    std::shared_ptr<Tag> tag;
};

struct ParallelForOptions
{
    // Items in each range, the last range taking what is left over; 0 splits
    // the loop into about four ranges per pool thread.
    int grainSize = 0;
};

// Runs processRange over [0, itemCount) in contiguous ranges, each taken by
// whichever of the pool's threads or the calling thread is free next, and
// returns once all have run. Ranges the pool cannot take, because it is busy or
// stopping, run on the calling thread. If a range throws, ranges not yet
// started are skipped and the first exception is rethrown here once every
// started range has returned.
void parallelFor(ThreadPool& pool,
                 int itemCount,
                 const std::function<void(Range<int> range)>& processRange,
                 const ParallelForOptions& options = {});

// Stops ThreadPool::shared() if anything ever created it. The first thread the
// shared pool starts after each shutdown pass adds this as a
// ShutdownOrder::last callback (Apps/Shutdown.h). Internal to eacp.
void stopSharedThreadPool();
} // namespace eacp::Threads
