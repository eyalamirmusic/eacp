#pragma once

#include "../Utils/Common.h"

#include <exception>
#include <utility>

namespace eacp::Plugins
{
// The one T a plugin module hosts; stop() it before the image is unmapped.
namespace Detail
{
template <typename T>
OwningPointer<T>& pluginObject()
{
    static auto object = OwningPointer<T> {};
    return object;
}
} // namespace Detail

// Replaces a running T. Non-zero when the constructor threw.
template <typename T, typename... Args>
int start(Args&&... args) noexcept
{
    try
    {
        Detail::pluginObject<T>().create(std::forward<Args>(args)...);
        return 0;
    }
    catch (const std::exception& e)
    {
        LOG("Plugin failed to start: ", e.what());
    }
    catch (...)
    {
        LOG("Plugin failed to start");
    }

    return 1;
}

// Safe when never started, and twice; a throwing destructor is logged.
template <typename T>
void stop() noexcept
{
    auto* object = Detail::pluginObject<T>().release();

    try
    {
        delete object;
    }
    catch (const std::exception& e)
    {
        LOG("Plugin failed to stop cleanly: ", e.what());
    }
    catch (...)
    {
        LOG("Plugin failed to stop cleanly");
    }
}

// Null when not running.
template <typename T>
T* get() noexcept
{
    return Detail::pluginObject<T>().get();
}
} // namespace eacp::Plugins
