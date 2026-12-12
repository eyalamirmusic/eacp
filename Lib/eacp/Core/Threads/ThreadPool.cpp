#include "ThreadPool.h"
#include "EventLoop.h"
#include "Mutex.h"
#include "Thread.h"
#include "../App/Shutdown.h"
#include "../Platform/Platform.h"
#include "../Platform/ScopedAutoReleasePool.h"
#include "../Utils/Singleton.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <exception>

namespace eacp::Threads
{
struct TaskGroup::Tag
{
    int outstanding = 0;
    bool closing = false;
};

namespace
{
using ThreadPoolDeadline = std::optional<SteadyDeadline>;
using ThreadPoolLock = ScopedLock;
using ThreadPoolGroup = std::shared_ptr<TaskGroup::Tag>;

struct ThreadPoolEntry
{
    PoolTask task;
    ThreadPoolGroup group;
    bool hasMainThreadCallbacks = false;
};

struct ThreadPoolCompletion
{
    Callback callback;
    ThreadPoolGroup group;
};

std::atomic<bool> threadPoolSharedCreated {false};

int threadPoolResolvedCount(int requested)
{
    if (requested > 0 && Platform::hasThreads())
        return requested;

    return ThreadPool::defaultThreadCount();
}

bool threadPoolRunWork(const Callback& work)
{
    auto pool = ScopedAutoReleasePool {};

    try
    {
        work();
        return true;
    }
    catch (const std::exception& e)
    {
        LOG("ThreadPool: task threw: ", e.what());
    }
    catch (...)
    {
        LOG("ThreadPool: task threw an unknown exception");
    }

    return false;
}

PoolTask threadPoolTaskWithDefaults(PoolTask task)
{
    for (auto* callback: {&task.work, &task.onMainThread, &task.onCancelled})
        if (!*callback)
            *callback = [] {};

    return task;
}
} // namespace

struct ThreadPool::State : std::enable_shared_from_this<ThreadPool::State>
{
    explicit State(const ThreadPoolOptions& optionsToUse)
        : options(optionsToUse)
        , threadCount(threadPoolResolvedCount(optionsToUse.threadCount))
    {
    }

    struct FinishGuard
    {
        ~FinishGuard()
        {
            auto lock = ThreadPoolLock(state.mutex);
            state.finish(group.get());
        }

        State& state;
        ThreadPoolGroup group;
    };

    // Not a thread_local: dyld never unloads an image holding one, and every
    // module linking eacp-core would then stay mapped after its last close.
    bool isCurrentThreadOurs() const
    {
        auto onMainThread = isMainThread();
        auto lock = ThreadPoolLock(mutex);

        if (onMainThread && mainThreadTasksRunning > 0)
            return true;

        return workerIds.contains(currentThreadId());
    }

    static bool isClosing(const ThreadPoolGroup& group)
    {
        return group != nullptr && group->closing;
    }

    bool submit(ThreadPoolEntry entry)
    {
        auto lock = ThreadPoolLock(mutex);

        if (stopping || isClosing(entry.group))
            return false;

        ++outstanding;

        auto wakesGroupWaiters = entry.group != nullptr;

        if (wakesGroupWaiters)
            ++entry.group->outstanding;

        queue.push_back(std::move(entry));

        if (runsOnMainThread())
        {
            scheduleMainThreadRun(lock);
            lock.unlock();
            progress.notifyAll();
            // The main thread stands in for the pool's threads, so the
            // shutdown pass that stops them still drops this queue.
            onThreadStarted();
            return true;
        }

        auto needsThread =
            static_cast<int>(queue.size()) > idleThreads + startingThreads
            && reservedThreads < threadCount;

        auto index = reservedThreads + 1;

        if (needsThread)
        {
            ++reservedThreads;
            ++startingThreads;
        }

        lock.unlock();
        workAvailable.notifyOne();

        if (wakesGroupWaiters)
            progress.notifyAll();

        if (needsThread)
        {
            startThread(index);
            onThreadStarted();
        }

        return true;
    }

    // A pool with no threads runs its queue on the main thread instead, one
    // task per loop turn so the loop keeps turning between them.
    bool runsOnMainThread() const { return threadCount == 0; }

    void scheduleMainThreadRun(ThreadPoolLock& lock)
    {
        if (mainThreadRunPending)
            return;

        mainThreadRunPending = true;
        lock.unlock();
        callAsync([self = shared_from_this()] { self->runOneOnMainThread(); });
        lock.lock();
    }

    void runOneOnMainThread()
    {
        auto lock = ThreadPoolLock(mutex);
        mainThreadRunPending = false;

        if (auto entry = takeFront())
            runEntry(lock, std::move(*entry));

        if (!queue.empty())
            scheduleMainThreadRun(lock);
    }

    // Unlocked: a realtime Thread's constructor waits for the new thread to
    // settle, and nothing else should wait behind that.
    void startThread(int index)
    {
        auto threadOptions = options.thread;

        if (!threadOptions.name.empty())
            threadOptions.name = Strings::concat(threadOptions.name, " ", index);

        auto thread = Thread {[this] { runWorker(); }, threadOptions};
        auto granted = thread.isRealtime();

        {
            auto lock = ThreadPoolLock(mutex);
            threads.add(std::move(thread));
            realtimeThreads += granted ? 1 : 0;
        }

        progress.notifyAll();
    }

    void runWorker()
    {
        auto lock = ThreadPoolLock(mutex);
        --startingThreads;
        workerIds.add(currentThreadId());

        while (!exiting)
        {
            if (queue.empty())
            {
                ++idleThreads;
                workAvailable.wait(lock);
                --idleThreads;
                continue;
            }

            auto entry = std::move(queue.front());
            queue.pop_front();
            runEntry(lock, std::move(entry));
        }

        workerIds.removeAllMatches(currentThreadId());
    }

    // Nothing a task captured is destroyed with the lock held: its destructor
    // may call back into the pool.
    void runEntry(ThreadPoolLock& lock, ThreadPoolEntry entry)
    {
        auto countedOnMainThread = runsOnMainThread() ? 1 : 0;
        mainThreadTasksRunning += countedOnMainThread;
        lock.unlock();
        auto succeeded = threadPoolRunWork(entry.task.work);
        auto delivers = succeeded && entry.hasMainThreadCallbacks;
        auto delivery = ThreadPoolCompletion {std::move(entry.task.onMainThread),
                                              std::move(entry.group)};
        entry = {};
        lock.lock();
        mainThreadTasksRunning -= countedOnMainThread;

        if (delivers && !stopping && !isClosing(delivery.group))
        {
            queueCompletion(lock, std::move(delivery));
            return;
        }

        lock.unlock();
        delivery.callback = nullptr;
        lock.lock();
        finish(delivery.group.get());
    }

    void finish(TaskGroup::Tag* group)
    {
        --outstanding;

        if (group != nullptr)
            --group->outstanding;

        progress.notifyAll();
    }

    void queueCompletion(ThreadPoolLock& lock, ThreadPoolCompletion completion)
    {
        completions.push_back(std::move(completion));
        progress.notifyAll();

        if (pokePending)
            return;

        pokePending = true;
        lock.unlock();
        callAsync([self = shared_from_this()] { self->deliverCompletions(); });
        lock.lock();
    }

    void deliverCompletions()
    {
        auto pool = ScopedAutoReleasePool {};

        {
            auto lock = ThreadPoolLock(mutex);
            pokePending = false;
        }

        while (auto completion = takeCompletion())
            runCompletion(std::move(*completion));
    }

    std::optional<ThreadPoolCompletion> takeCompletion()
    {
        auto lock = ThreadPoolLock(mutex);

        if (completions.empty())
            return std::nullopt;

        auto completion = std::move(completions.front());
        completions.pop_front();
        return completion;
    }

    void runCompletion(ThreadPoolCompletion completion)
    {
        auto guard = FinishGuard {*this, std::move(completion.group)};
        completion.callback();
    }

    int cancel(TaskGroup::Tag* group)
    {
        auto removed = std::deque<ThreadPoolEntry> {};
        auto toDeliver = std::deque<ThreadPoolCompletion> {};
        auto lock = ThreadPoolLock(mutex);

        for (auto it = queue.begin(); it != queue.end();)
        {
            if (group != nullptr && it->group.get() != group)
            {
                ++it;
                continue;
            }

            if (it->hasMainThreadCallbacks)
                toDeliver.push_back({std::move(it->task.onCancelled), it->group});
            else
                finish(it->group.get());

            removed.push_back(std::move(*it));
            it = queue.erase(it);
        }

        for (auto& completion: toDeliver)
            queueCompletion(lock, std::move(completion));

        return static_cast<int>(removed.size());
    }

    int& outstandingFor(TaskGroup::Tag* group)
    {
        return group != nullptr ? group->outstanding : outstanding;
    }

    std::optional<ThreadPoolEntry> takeQueued(TaskGroup::Tag* group)
    {
        for (auto it = queue.begin(); it != queue.end(); ++it)
        {
            if (it->group.get() == group)
            {
                auto entry = std::move(*it);
                queue.erase(it);
                return entry;
            }
        }

        return std::nullopt;
    }

    std::optional<ThreadPoolEntry> takeFront()
    {
        if (queue.empty())
            return std::nullopt;

        auto entry = std::move(queue.front());
        queue.pop_front();
        return entry;
    }

    bool wait(ThreadPoolGroup keptAlive, ThreadPoolDeadline deadline)
    {
        auto* group = keptAlive.get();
        auto onMainThread = isMainThread();
        auto onPoolThread = isCurrentThreadOurs();
        auto lock = ThreadPoolLock(mutex);

        while (outstandingFor(group) > 0)
        {
            if (deadline
                && SteadyDeadline::now().nanoseconds >= deadline->nanoseconds)
                return false;

            if (onMainThread && !completions.empty())
            {
                auto completion = std::move(completions.front());
                completions.pop_front();
                lock.unlock();
                {
                    auto pool = ScopedAutoReleasePool {};
                    runCompletion(std::move(completion));
                }
                lock.lock();
                continue;
            }

            if (onPoolThread && group != nullptr)
            {
                if (auto entry = takeQueued(group))
                {
                    runEntry(lock, std::move(*entry));
                    continue;
                }
            }

            if (runsOnMainThread())
            {
                auto entry = group != nullptr ? takeQueued(group) : takeFront();

                if (!entry)
                    return false;

                runEntry(lock, std::move(*entry));
                continue;
            }

            if (deadline)
                progress.waitUntil(lock, *deadline);
            else
                progress.wait(lock);
        }

        return true;
    }

    // Moves what matches into `dropped`, which the caller destroys unlocked.
    template <typename Container, typename Predicate>
    void dropMatching(Container& container, Predicate&& matches, Container& dropped)
    {
        for (auto it = container.begin(); it != container.end();)
        {
            if (matches(*it))
            {
                finish(it->group.get());
                dropped.push_back(std::move(*it));
                it = container.erase(it);
            }
            else
                ++it;
        }
    }

    void closeGroup(TaskGroup::Tag* group)
    {
        auto droppedEntries = std::deque<ThreadPoolEntry> {};
        auto droppedCompletions = std::deque<ThreadPoolCompletion> {};
        auto lock = ThreadPoolLock(mutex);
        group->closing = true;

        auto inGroup = [group](const auto& item)
        { return item.group.get() == group; };

        while (true)
        {
            dropMatching(queue, inGroup, droppedEntries);
            dropMatching(completions, inGroup, droppedCompletions);

            if (group->outstanding == 0 || runsOnMainThread())
                return;

            progress.wait(lock);
        }
    }

    void stop()
    {
        assert(!isCurrentThreadOurs() && "ThreadPool::stop from its own thread");

        if (isCurrentThreadOurs())
            return;

        auto stopLock = ScopedLock(stopMutex);
        auto everything = [](const auto&) { return true; };
        auto joining = Vector<Thread> {};
        auto droppedEntries = std::deque<ThreadPoolEntry> {};
        auto droppedCompletions = std::deque<ThreadPoolCompletion> {};

        {
            auto lock = ThreadPoolLock(mutex);
            stopping = true;
            exiting = true;
            dropMatching(queue, everything, droppedEntries);
            dropMatching(completions, everything, droppedCompletions);
            progress.wait(lock,
                          [this] { return threads.size() == reservedThreads; });
            joining = std::move(threads);
            threads.clear();
            realtimeThreads = 0;
        }

        workAvailable.notifyAll();
        droppedEntries.clear();
        droppedCompletions.clear();

        for (auto& thread: joining)
            thread.join();

        {
            auto lock = ThreadPoolLock(mutex);
            dropMatching(completions, everything, droppedCompletions);
            stopping = false;
            exiting = false;
            pokePending = false;
            mainThreadRunPending = false;
            idleThreads = 0;
            startingThreads = 0;
            reservedThreads = 0;
        }

        progress.notifyAll();
    }

    const ThreadPoolOptions options;
    const int threadCount;
    Callback onThreadStarted = [] {};

    mutable Mutex mutex;
    Mutex stopMutex;
    ConditionVariable workAvailable;
    ConditionVariable progress;
    std::deque<ThreadPoolEntry> queue;
    std::deque<ThreadPoolCompletion> completions;
    Vector<Thread> threads;
    Vector<std::uint64_t> workerIds;
    int outstanding = 0;
    int idleThreads = 0;
    int reservedThreads = 0;
    int startingThreads = 0;
    int realtimeThreads = 0;
    int mainThreadTasksRunning = 0;
    bool pokePending = false;
    bool mainThreadRunPending = false;
    bool stopping = false;
    bool exiting = false;
};

ThreadPool::ThreadPool()
    : ThreadPool(ThreadPoolOptions {})
{
}

ThreadPool::ThreadPool(const ThreadPoolOptions& optionsToUse)
    : state(std::make_shared<State>(optionsToUse))
{
}

ThreadPool::~ThreadPool()
{
    stop();
}

namespace
{
std::atomic<bool> sharedThreadPoolStopRegistered {false};

void stopSharedThreadPoolAtShutdown()
{
    sharedThreadPoolStopRegistered = false;
    stopSharedThreadPool();
}

// Each pass of the shutdown callbacks clears the list, so the stop is added
// again by the first thread the pool starts after it.
void registerSharedThreadPoolStop()
{
    if (!sharedThreadPoolStopRegistered.exchange(true))
        Apps::addShutdownCallback(stopSharedThreadPoolAtShutdown,
                                  Apps::ShutdownOrder::last);
}
} // namespace

ThreadPool& ThreadPool::shared()
{
    static auto& pool = []() -> ThreadPool&
    {
        auto& created = Singleton::get<ThreadPool>();
        created.state->onThreadStarted = registerSharedThreadPoolStop;
        return created;
    }();

    threadPoolSharedCreated = true;
    return pool;
}

int ThreadPool::defaultThreadCount()
{
    if constexpr (!Platform::hasThreads())
        return 0;

    auto cores = hardwareConcurrency();
    return cores == 0 ? 2 : std::max(cores, 1);
}

bool ThreadPool::submit(Callback work)
{
    auto task = PoolTask {.work = std::move(work)};
    return state->submit(
        {threadPoolTaskWithDefaults(std::move(task)), nullptr, false});
}

bool ThreadPool::submit(PoolTask task)
{
    return state->submit(
        {threadPoolTaskWithDefaults(std::move(task)), nullptr, true});
}

int ThreadPool::cancelPending()
{
    return state->cancel(nullptr);
}

void ThreadPool::waitUntilIdle()
{
    assert(!isPoolThread() && "ThreadPool::waitUntilIdle from its own thread");

    if (!isPoolThread())
        state->wait(nullptr, std::nullopt);
}

bool ThreadPool::waitUntilIdleFor(Time::MS timeout)
{
    assert(!isPoolThread() && "ThreadPool::waitUntilIdleFor from its own thread");

    if (isPoolThread())
        return false;

    return state->wait(nullptr, SteadyDeadline::after(timeout));
}

bool ThreadPool::isIdle() const
{
    auto lock = ThreadPoolLock(state->mutex);
    return state->outstanding == 0;
}

void ThreadPool::stop()
{
    state->stop();
}

int ThreadPool::threadCount() const
{
    return state->threadCount;
}

int ThreadPool::startedThreadCount() const
{
    auto lock = ThreadPoolLock(state->mutex);
    return state->threads.size();
}

int ThreadPool::realtimeThreadCount() const
{
    auto lock = ThreadPoolLock(state->mutex);
    return state->realtimeThreads;
}

bool ThreadPool::isPoolThread() const
{
    return state->isCurrentThreadOurs();
}

const ThreadPoolOptions& ThreadPool::options() const
{
    return state->options;
}

TaskGroup::TaskGroup()
    : TaskGroup(ThreadPool::shared())
{
}

TaskGroup::TaskGroup(ThreadPool& poolToUse)
    : pool(poolToUse)
    , tag(std::make_shared<Tag>())
{
}

TaskGroup::~TaskGroup()
{
    pool.state->closeGroup(tag.get());
}

bool TaskGroup::submit(Callback work)
{
    auto task = PoolTask {.work = std::move(work)};
    return pool.state->submit(
        {threadPoolTaskWithDefaults(std::move(task)), tag, false});
}

bool TaskGroup::submit(PoolTask task)
{
    return pool.state->submit(
        {threadPoolTaskWithDefaults(std::move(task)), tag, true});
}

int TaskGroup::cancelPending()
{
    return pool.state->cancel(tag.get());
}

void TaskGroup::wait()
{
    pool.state->wait(tag, std::nullopt);
}

bool TaskGroup::waitFor(Time::MS timeout)
{
    return pool.state->wait(tag, SteadyDeadline::after(timeout));
}

bool TaskGroup::isIdle() const
{
    auto lock = ThreadPoolLock(pool.state->mutex);
    return tag->outstanding == 0;
}

namespace
{
constexpr auto parallelForRangesPerThread = 4;

int parallelForDivideRoundingUp(int numerator, int denominator)
{
    auto wideNumerator = static_cast<std::int64_t>(numerator);
    auto quotient = (wideNumerator + denominator - 1) / denominator;
    return static_cast<int>(quotient);
}

int parallelForResolvedGrainSize(int itemCount, int requested, int threadCount)
{
    if (requested > 0)
        return requested;

    auto targetRangeCount = std::max(threadCount, 1) * parallelForRangesPerThread;
    return parallelForDivideRoundingUp(itemCount, targetRangeCount);
}

class ParallelForLoop
{
public:
    ParallelForLoop(int itemCountToUse,
                    int grainSizeToUse,
                    const std::function<void(Range<int>)>& processRangeToUse)
        : itemCount(itemCountToUse)
        , grainSize(grainSizeToUse)
        , rangeCount(parallelForDivideRoundingUp(itemCount, grainSize))
        , processRange(processRangeToUse)
    {
    }

    int getRangeCount() const { return rangeCount; }

    void runRangesUntilNoneAreLeft()
    {
        while (auto range = claimNextRange())
        {
            try
            {
                processRange(*range);
            }
            catch (...)
            {
                recordFailure(std::current_exception());
            }
        }
    }

    void rethrowFirstFailure()
    {
        if (firstFailure)
            std::rethrow_exception(firstFailure);
    }

private:
    std::optional<Range<int>> claimNextRange()
    {
        if (hasFailed)
            return std::nullopt;

        auto rangeIndex = nextRangeIndex++;

        if (rangeIndex >= rangeCount)
            return std::nullopt;

        auto wideStart = rangeIndex * grainSize;
        auto start = static_cast<int>(wideStart);
        return Range<int> {start, std::min(grainSize, itemCount - start)};
    }

    void recordFailure(std::exception_ptr failure)
    {
        auto lock = ScopedLock(failureMutex);

        if (!firstFailure)
            firstFailure = std::move(failure);

        hasFailed = true;
    }

    const int itemCount;
    const int grainSize;
    const int rangeCount;
    const std::function<void(Range<int>)>& processRange;

    std::atomic<std::int64_t> nextRangeIndex {0};
    std::atomic<bool> hasFailed {false};
    Mutex failureMutex;
    std::exception_ptr firstFailure;
};
} // namespace

void parallelFor(ThreadPool& pool,
                 int itemCount,
                 const std::function<void(Range<int> range)>& processRange,
                 const ParallelForOptions& options)
{
    if (itemCount <= 0)
        return;

    auto grainSize = parallelForResolvedGrainSize(
        itemCount, options.grainSize, pool.threadCount());
    auto loop = ParallelForLoop {itemCount, grainSize, processRange};
    auto helperCount = std::min(loop.getRangeCount() - 1, pool.threadCount());
    auto group = TaskGroup {pool};

    for (auto helper = 0; helper < helperCount; ++helper)
        group.submit([&loop] { loop.runRangesUntilNoneAreLeft(); });

    loop.runRangesUntilNoneAreLeft();
    group.cancelPending();
    group.wait();
    loop.rethrowFirstFailure();
}

void stopSharedThreadPool()
{
    if (threadPoolSharedCreated)
        ThreadPool::shared().stop();
}
} // namespace eacp::Threads
