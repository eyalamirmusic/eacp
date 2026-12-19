#pragma once

#include "../Utils/Common.h"

namespace eacp::Apps
{
// `last` callbacks run after every `normal` one, including normal ones added
// meanwhile.
enum class ShutdownOrder
{
    normal,
    last
};

// Any thread. Runs once on the main thread at shutdown or restart(),
// last-registered first within each order.
void addShutdownCallback(Callback callback,
                         ShutdownOrder order = ShutdownOrder::normal);

// The reference stays valid until a normal shutdown callback destroys the
// object on the main thread.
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
// Main thread only.
void runShutdownCallbacks();

int shutdownCallbackCount(ShutdownOrder order);
} // namespace Detail
} // namespace eacp::Apps
