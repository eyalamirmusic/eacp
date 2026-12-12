#pragma once

#include "Async.h"
#include "Thread.h"
#include "ThreadPool.h"

#include <concepts>
#include <functional>
#include <memory>
#include <optional>
#include <type_traits>

namespace eacp::Threads
{
namespace detail
{
template <typename Work>
using LaunchAsyncResult = std::invoke_result_t<std::decay_t<Work>>;

template <typename Work>
concept LaunchableWork =
    std::move_constructible<std::decay_t<Work>> && std::invocable<std::decay_t<Work>>
    && !std::is_reference_v<LaunchAsyncResult<Work>>;

std::string getNotStandardExceptionMessage();
std::string getCancelledBeforeStartingMessage();
std::string getRefusedMessage();

template <typename Work>
class LaunchedWork
{
public:
    using Result = std::invoke_result_t<Work>;

    explicit LaunchedWork(Work workToRun)
        : work(std::move(workToRun))
    {
    }

    Async<Result> getAsync() const { return promise.get(); }

    void run()
    {
        try
        {
            runDestroyingTheWorkOnThisThread();
        }
        catch (...)
        {
            failure = describeCaughtException(getNotStandardExceptionMessage());
        }
    }

    void settle()
    {
        if (failure)
            promise.reject(*failure);
        else if constexpr (std::is_void_v<Result>)
            promise.resolve();
        else
            promise.resolve(std::move(*result.value));
    }

    void rejectAsCancelledBeforeStarting() const
    {
        promise.reject(getCancelledBeforeStartingMessage());
    }

    void rejectAsRefused() const
    {
        if (isMainThread())
            promise.reject(getRefusedMessage());
        else
            callAsync([refused = promise] { refused.reject(getRefusedMessage()); });
    }

private:
    void runDestroyingTheWorkOnThisThread()
    {
        auto workToRun = std::move(work);

        if constexpr (std::is_void_v<Result>)
            std::invoke(std::move(workToRun));
        else
            result.value = std::invoke(std::move(workToRun));
    }

    Work work;
    AsyncPromise<Result> promise;
    AsyncValue<Result> result;
    std::optional<std::string> failure;
};

template <typename Work>
std::shared_ptr<LaunchedWork<std::decay_t<Work>>> makeLaunchedWork(Work&& work)
{
    return std::make_shared<LaunchedWork<std::decay_t<Work>>>(
        std::forward<Work>(work));
}

template <typename Target, typename Work>
Async<LaunchAsyncResult<Work>> submitLaunchedWork(Target& target, Work&& work)
{
    auto job = makeLaunchedWork(std::forward<Work>(work));

    auto submitted = target.submit(
        PoolTask {.work = [job] { job->run(); },
                  .onMainThread = [job] { job->settle(); },
                  .onCancelled = [job] { job->rejectAsCancelledBeforeStarting(); }});

    if (!submitted)
        job->rejectAsRefused();

    return job->getAsync();
}
} // namespace detail

// Runs work once on a thread started by launch() with these options, and settles
// the Async on the main thread: resolved with what work returned, or rejected
// with what it threw. Callable from any thread; use the Async on the main
// thread. The continuations run whenever work finishes, so what they capture
// must outlive it: an owner that can go first runs its work in a TaskGroup.
template <typename Work>
    requires detail::LaunchableWork<Work>
Async<detail::LaunchAsyncResult<Work>> launchAsync(Work&& work,
                                                   const ThreadOptions& options = {})
{
    auto job = detail::makeLaunchedWork(std::forward<Work>(work));

    launch(
        [job]
        {
            job->run();
            callAsync([job] { job->settle(); });
        },
        options);

    return job->getAsync();
}

// The same on one of pool's threads. cancelPending() before it starts rejects
// the Async, and so does a pool already stopping, which refuses the work; a
// pool that stops before settling it leaves it pending.
template <typename Work>
    requires detail::LaunchableWork<Work>
Async<detail::LaunchAsyncResult<Work>> launchAsync(Work&& work, ThreadPool& pool)
{
    return detail::submitLaunchedWork(pool, std::forward<Work>(work));
}

// The same in group. Destroying the group waits for work that is running and
// leaves the Async pending, so no continuation runs after the group is gone.
// A group already being destroyed refuses the work and rejects the Async.
template <typename Work>
    requires detail::LaunchableWork<Work>
Async<detail::LaunchAsyncResult<Work>> launchAsync(Work&& work, TaskGroup& group)
{
    return detail::submitLaunchedWork(group, std::forward<Work>(work));
}
} // namespace eacp::Threads
