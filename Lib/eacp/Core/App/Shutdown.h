#pragma once

#include "../Utils/Common.h"

namespace eacp::Apps
{
// `last` callbacks run once every `normal` one has, including those added while
// the normal ones ran. eacp registers the shared ThreadPool's stop and the
// join of launched threads as `last`, so a normal callback may still use both.
enum class ShutdownOrder
{
    normal,
    last
};

// Runs `callback` on the main thread when the app shuts down: once run<T>()
// has destroyed the app (and each time restart() does), when run(func) or
// runConsole has finished, and in detachCurrentThreadAsMain. Each order runs
// last-registered first, like destructors, each callback exactly once, and the
// list is then empty for the next app. One registered while they run runs in
// the same pass, a normal one before any further last one. Callable from any
// thread.
void addShutdownCallback(Callback callback,
                         ShutdownOrder order = ShutdownOrder::normal);

// Constructs a T that lives until the app shuts down, destroyed on the main
// thread by the normal callbacks above, in their order. The reference stays
// valid until then: `auto& cache = Apps::createAppScoped<Cache>(path);`.
template <typename T, typename... Args>
T& createAppScoped(Args&&... args)
{
    auto object = std::make_shared<T>(std::forward<Args>(args)...);
    auto& reference = *object;
    addShutdownCallback([object = std::move(object)]() mutable { object.reset(); });
    return reference;
}

namespace Detail
{
// Runs and removes every registered callback. Main thread only.
void runShutdownCallbacks();

int shutdownCallbackCount(ShutdownOrder order);
} // namespace Detail
} // namespace eacp::Apps
