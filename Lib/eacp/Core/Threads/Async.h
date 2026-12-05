#pragma once

#include "EventLoop.h"
#include "Thread.h"
#include "ThreadUtils.h"

#include <coroutine>
#include <exception>
#include <stdexcept>
#include <type_traits>

namespace eacp::Threads
{

struct AsyncError : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

namespace detail
{
template <typename T>
struct AsyncValue
{
    std::optional<T> value;
};

template <>
struct AsyncValue<void>
{
};

template <typename T>
struct OnValueCallbackType
{
    using type = std::function<void(T)>;
};

template <>
struct OnValueCallbackType<void>
{
    using type = Callback;
};

template <typename T>
struct AsyncState : AsyncValue<T>
{
    enum class Status
    {
        Pending,
        Resolved,
        Rejected
    };

    void settle()
    {
        auto fired = std::move(continuations);
        for (auto& c: fired)
            c();
    }

    Status status = Status::Pending;
    std::string error;
    Vector<Callback> continuations;
};
} // namespace detail

template <typename T>
class Async;

template <typename T = void>
class AsyncPromise
{
public:
    AsyncPromise()
        : state(std::make_shared<detail::AsyncState<T>>())
    {
    }

    Async<T> get() const { return Async<T> {state}; }

    template <typename Self = T>
        requires(!std::is_void_v<Self>)
    void resolve(Self value) const
    {
        assertMainThread();
        if (state->status != detail::AsyncState<T>::Status::Pending)
            return;
        state->value = std::move(value);
        state->status = detail::AsyncState<T>::Status::Resolved;
        state->settle();
    }

    template <typename Self = T>
        requires std::is_void_v<Self>
    void resolve() const
    {
        assertMainThread();
        if (state->status != detail::AsyncState<T>::Status::Pending)
            return;
        state->status = detail::AsyncState<T>::Status::Resolved;
        state->settle();
    }

    void reject(std::string message) const
    {
        assertMainThread();
        if (state->status != detail::AsyncState<T>::Status::Pending)
            return;
        state->error = std::move(message);
        state->status = detail::AsyncState<T>::Status::Rejected;
        state->settle();
    }

    // Leaves the Async pending forever and drops every continuation queued
    // on it, so nothing runs and nothing it captured is kept alive. For an
    // owner going away whose callers must not hear from it again.
    void abandon() const
    {
        assertMainThread();
        if (state->status != detail::AsyncState<T>::Status::Pending)
            return;
        state->continuations.clear();
    }

private:
    std::shared_ptr<detail::AsyncState<T>> state;
};

namespace detail
{
template <typename T>
struct PromiseReturn
{
    void return_value(T value) { promise.resolve(std::move(value)); }

    AsyncPromise<T> promise;
};

template <>
struct PromiseReturn<void>
{
    void return_void() { promise.resolve(); }

    AsyncPromise<void> promise;
};
} // namespace detail

template <typename T = void>
class Async
{
public:
    using ValueType = T;

    using OnValueCallback = typename detail::OnValueCallbackType<T>::type;
    using OnErrorCallback = std::function<void(const std::string&)>;

    Async() = default;

    bool isReady() const
    {
        return state && state->status != detail::AsyncState<T>::Status::Pending;
    }

    bool isResolved() const
    {
        return state && state->status == detail::AsyncState<T>::Status::Resolved;
    }

    bool isRejected() const
    {
        return state && state->status == detail::AsyncState<T>::Status::Rejected;
    }

    void then(OnValueCallback onValue, OnErrorCallback onError = {}) const
    {
        auto s = state;
        auto cont = [s,
                     valueCallback = std::move(onValue),
                     errorCallback = std::move(onError)]
        {
            if (s->status == detail::AsyncState<T>::Status::Resolved)
            {
                if (valueCallback)
                    invokeValue(*s, valueCallback);
            }
            else if (errorCallback)
            {
                errorCallback(s->error);
            }
        };

        if (s->status == detail::AsyncState<T>::Status::Pending)
            s->continuations.push_back(std::move(cont));
        else
            cont();
    }

    T waitFor(Time::MS timeout)
    {
        pumpUntilSettled(timeout);
        throwIfRejected();

        if constexpr (!std::is_void_v<T>)
            return std::move(*state->value);
    }

    bool await_ready() const noexcept { return isReady(); }

    void await_suspend(std::coroutine_handle<> handle) const
    {
        state->continuations.push_back([handle] { handle.resume(); });
    }

    T await_resume()
    {
        throwIfRejected();
        if constexpr (!std::is_void_v<T>)
            return std::move(*state->value);
    }

    struct promise_type : detail::PromiseReturn<T>
    {
        Async<T> get_return_object() { return this->promise.get(); }
        std::suspend_never initial_suspend() noexcept { return {}; }
        std::suspend_never final_suspend() noexcept { return {}; }

        void unhandled_exception()
        {
            try
            {
                std::rethrow_exception(std::current_exception());
            }
            catch (const std::exception& e)
            {
                this->promise.reject(e.what());
            }
            catch (...)
            {
                this->promise.reject("Unknown exception in Async coroutine");
            }
        }
    };

private:
    friend class AsyncPromise<T>;

    explicit Async(std::shared_ptr<detail::AsyncState<T>> s)
        : state(std::move(s))
    {
    }

    static void invokeValue(detail::AsyncState<T>& s, const OnValueCallback& cb)
    {
        if constexpr (std::is_void_v<T>)
            cb();
        else
            cb(*s.value);
    }

    void pumpUntilSettled(Time::MS timeout)
    {
        assertMainThread();
        if (!state)
            throw AsyncError {"Async::waitFor on empty Async"};

        if (state->status != detail::AsyncState<T>::Status::Pending)
            return;

        state->continuations.push_back([] { stopEventLoop(); });

        // Other code (e.g. a Window's onQuit-via-callAsync) may call
        // stopEventLoop from a queued callback that has nothing to do
        // with this Async. If that happens, runEventLoopFor returns
        // before our state has settled — re-enter and keep pumping
        // until either the state actually settles or the deadline
        // expires.
        auto deadline = Time::Deadline {timeout};
        while (state->status == detail::AsyncState<T>::Status::Pending
               && !deadline.expired())
            runEventLoopFor(deadline.remaining());

        if (state->status == detail::AsyncState<T>::Status::Pending)
            throw AsyncError {"Async::waitFor timed out"};
    }

    void throwIfRejected()
    {
        if (state->status == detail::AsyncState<T>::Status::Rejected)
            throw AsyncError {state->error};
    }

    std::shared_ptr<detail::AsyncState<T>> state;
};

Async<void> delay(Time::MS duration);

namespace detail
{
inline constexpr auto launchAsyncUnknownFailure =
    "Threads::launchAsync: work threw an unknown exception";

template <typename T>
void launchAsyncSettleOnMainThread(AsyncPromise<T>& promise,
                                   std::function<T()>& work)
{
    if constexpr (std::is_void_v<T>)
    {
        work();
        callAsync([promise = std::move(promise)] { promise.resolve(); });
    }
    else
    {
        auto value = work();
        callAsync([promise = std::move(promise), value = std::move(value)]() mutable
                  { promise.resolve(std::move(value)); });
    }
}
} // namespace detail

// Main thread only. Runs work through launch() with these options and settles
// the Async on the main thread: its value, or a rejection with what it threw.
template <typename T>
Async<T> launchAsync(std::function<T()> work, const ThreadOptions& options = {})
{
    assertMainThread();
    auto promise = AsyncPromise<T> {};
    auto result = promise.get();

    launch(
        [promise = std::move(promise), work = std::move(work)]() mutable
        {
            try
            {
                detail::launchAsyncSettleOnMainThread(promise, work);
            }
            catch (const std::exception& e)
            {
                callAsync(
                    [promise = std::move(promise), message = std::string {e.what()}]
                    { promise.reject(message); });
            }
            catch (...)
            {
                callAsync([promise = std::move(promise)]
                          { promise.reject(detail::launchAsyncUnknownFailure); });
            }
        },
        options);

    return result;
}

} // namespace eacp::Threads
