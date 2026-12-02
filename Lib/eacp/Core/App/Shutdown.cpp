#include "Shutdown.h"
#include "../Threads/Mutex.h"
#include "../Utils/Singleton.h"

namespace eacp::Apps
{
namespace
{
struct ShutdownCallbacks
{
    Vector<Callback>& listFor(ShutdownOrder order)
    {
        return order == ShutdownOrder::last ? last : normal;
    }

    Threads::Mutex mutex;
    Vector<Callback> normal;
    Vector<Callback> last;
};

ShutdownCallbacks& shutdownCallbacks()
{
    return Singleton::getImmortal<ShutdownCallbacks>();
}

std::optional<Callback> takeFrom(Vector<Callback>& callbacks)
{
    if (callbacks.empty())
        return std::nullopt;

    auto callback = std::move(callbacks.back());
    callbacks.pop_back();
    return callback;
}

std::optional<Callback> takeNextShutdownCallback()
{
    auto& registry = shutdownCallbacks();
    auto lock = Threads::ScopedLock(registry.mutex);

    if (auto callback = takeFrom(registry.normal))
        return callback;

    return takeFrom(registry.last);
}
} // namespace

void addShutdownCallback(Callback callback, ShutdownOrder order)
{
    if (!callback)
        return;

    auto& registry = shutdownCallbacks();
    auto lock = Threads::ScopedLock(registry.mutex);
    registry.listFor(order).add(std::move(callback));
}

void Detail::runShutdownCallbacks()
{
    while (auto callback = takeNextShutdownCallback())
        (*callback)();
}

int Detail::shutdownCallbackCount(ShutdownOrder order)
{
    auto& registry = shutdownCallbacks();
    auto lock = Threads::ScopedLock(registry.mutex);
    return static_cast<int>(registry.listFor(order).size());
}
} // namespace eacp::Apps
