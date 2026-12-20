#pragma once

#include "EventLoop.h"

#include <memory>

namespace eacp::Threads
{
// A member destroyed with its owner, on the main thread: work it posted that has
// not run yet is skipped from then on.
class AsyncScope
{
public:
    AsyncScope() = default;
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

    // For a sink on a thread that may outlive the owner: each call posts func,
    // with copies of its arguments, to the main thread.
    template <typename Func>
    auto wrap(Func func) const
    {
        return [token = std::weak_ptr {token}, func = std::move(func)](auto... args)
        {
            callAsync(
                [token, func, args...]() mutable
                {
                    if (!token.expired())
                        func(args...);
                });
        };
    }

private:
    template <typename Func>
    Callback guarded(Func func) const
    {
        return [token = std::weak_ptr {token}, func = std::move(func)]() mutable
        {
            if (!token.expired())
                func();
        };
    }

    std::shared_ptr<bool> token = std::make_shared<bool>();
};
} // namespace eacp::Threads
