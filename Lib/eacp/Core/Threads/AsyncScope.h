#pragma once

#include "EventLoop.h"
#include "Mutex.h"
#include "ThreadUtils.h"

#include <memory>

namespace eacp::Threads
{
// A member destroyed with its owner, on any thread: work it posted that has not
// started is skipped from then on, and the destructor waits for any running.
class AsyncScope
{
public:
    AsyncScope() = default;
    ~AsyncScope();

    AsyncScope(const AsyncScope&) = delete;
    AsyncScope& operator=(const AsyncScope&) = delete;

    // From any thread while the owner lives; func runs on the main thread.
    template <typename Func>
    void call(Func func) const
    {
        callAsync(guarded(std::move(func)));
    }

    template <typename Func>
    void callAfter(Time::MS delay, Func func) const
    {
        Threads::callAfter(delay, guarded(std::move(func)));
    }

    // Runs func before returning on the main thread; elsewhere it is call(func).
    template <typename Func>
    void callOnMessageThread(Func func) const
    {
        if (isMainThread())
            runIfAlive(std::shared_ptr {state}, func);
        else
            call(std::move(func));
    }

    // For a sink on a thread that may outlive the owner: each call posts func,
    // with copies of its arguments, to the main thread.
    template <typename Func>
    auto wrap(Func func) const
    {
        return [weak = std::weak_ptr {state}, func = std::move(func)](auto... args)
        {
            callAsync([weak, func, args...]() mutable
                      { runIfAlive(weak.lock(), [&] { func(args...); }); });
        };
    }

private:
    struct State
    {
        RecursiveMutex mutex;
        bool alive = true;
    };

    template <typename Func>
    static void runIfAlive(const std::shared_ptr<State>& target, Func&& func)
    {
        if (target == nullptr)
            return;

        auto lock = ScopedRecursiveLock {target->mutex};

        if (target->alive)
            func();
    }

    template <typename Func>
    Callback guarded(Func func) const
    {
        return [weak = std::weak_ptr {state}, func = std::move(func)]() mutable
        { runIfAlive(weak.lock(), func); };
    }

    std::shared_ptr<State> state = std::make_shared<State>();
};

inline AsyncScope::~AsyncScope()
{
    auto lock = ScopedRecursiveLock {state->mutex};
    state->alive = false;
}
} // namespace eacp::Threads
