#pragma once

#include "Component.h"

#include <type_traits>

namespace eacp::UI
{
// Goes null when Component's destructor starts, after the derived destructor.
// Message thread only.
template <typename T>
class SafePointer
{
    static_assert(std::is_base_of_v<Component, T>,
                  "SafePointer points at components");

public:
    SafePointer() = default;

    SafePointer(T* componentToUse)
        : component(componentToUse)
        , token(tokenFor(componentToUse))
    {
    }

    SafePointer(T& componentToUse)
        : SafePointer(&componentToUse)
    {
    }

    SafePointer& operator=(T* componentToUse)
    {
        component = componentToUse;
        token = tokenFor(componentToUse);
        return *this;
    }

    T* get() const { return token.expired() ? nullptr : component; }

    operator T*() const { return get(); }
    T* operator->() const { return get(); }
    T& operator*() const { return *get(); }

private:
    static std::weak_ptr<bool> tokenFor(T* componentToUse)
    {
        if (componentToUse == nullptr)
            return {};

        return static_cast<const Component*>(componentToUse)->getLifetimeToken();
    }

    T* component = nullptr;
    std::weak_ptr<bool> token;
};
} // namespace eacp::UI
