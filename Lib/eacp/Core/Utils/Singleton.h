#pragma once

#include <cstddef>
#include <new>
#include <utility>

namespace eacp::Singleton
{
template <typename T>
T& get()
{
    static T object;
    return object;
}

// args construct T on the first call and are ignored after.
template <typename T, typename Arg, typename... Args>
T& get(Arg&& arg, Args&&... args)
{
    static T object(std::forward<Arg>(arg), std::forward<Args>(args)...);
    return object;
}

// Never destroyed: for a registry whose entries deregister from destructors
// that may run after static destruction.
template <typename T>
T& getImmortal()
{
    alignas(T) static std::byte storage[sizeof(T)];
    static auto* object = new (storage) T();
    return *object;
}
} // namespace eacp::Singleton