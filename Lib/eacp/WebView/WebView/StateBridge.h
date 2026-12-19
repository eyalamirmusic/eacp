#pragma once

#include "EventRegistry.h"

#include <Miro/Bridge.h>

namespace eacp::Graphics
{

using StateBinder = std::function<OwningPointer<EA::Listener>(Miro::Bridge&)>;

namespace Detail
{

inline Vector<StateBinder>& stateBinderRegistry()
{
    static auto registry = Vector<StateBinder> {};
    return registry;
}

template <typename Store>
inline void registerStateBinder(Store& (*accessor)(), std::string eventName)
{
    stateBinderRegistry().add(
        [accessor, event = std::move(eventName)](
            Miro::Bridge& bridge) -> OwningPointer<EA::Listener>
        {
            auto& store = accessor();
            return makeOwned<EA::Listener>(
                store,
                [&store, &bridge, event] { bridge.emit(event, store.get()); },
                EA::Listener::Modes::TriggerOnEvent);
        });
}

} // namespace Detail

Vector<OwningPointer<EA::Listener>> attachStaticStateBinders(Miro::Bridge& bridge);

} // namespace eacp::Graphics

#define EACP_STATE_CAT2(a, b) a##b
#define EACP_STATE_CAT(a, b) EACP_STATE_CAT2(a, b)

// In a source file, not a header. See README.md, "State and events".
#define EACP_STATE(T, accessor, eventName)                                          \
    namespace                                                                       \
    {                                                                               \
    [[maybe_unused]] const auto EACP_STATE_CAT(eacpState_, __LINE__) = []           \
    {                                                                               \
        ::eacp::Graphics::Detail::registerEvent<T>(#eventName);                     \
        ::eacp::Graphics::Detail::registerStateBinder(&(accessor), #eventName);     \
        return 0;                                                                   \
    }();                                                                            \
    }

#define EACP_KEYED_STATE(T, accessor, eventName, collectionField, keyField)         \
    namespace                                                                       \
    {                                                                               \
    [[maybe_unused]] const auto EACP_STATE_CAT(eacpKeyedState_, __LINE__) = []      \
    {                                                                               \
        ::eacp::Graphics::Detail::registerKeyedEvent<T>(                            \
            #eventName, #collectionField, #keyField);                               \
        ::eacp::Graphics::Detail::registerStateBinder(&(accessor), #eventName);     \
        return 0;                                                                   \
    }();                                                                            \
    }

#define EACP_EVENT(name, ...)                                                       \
    namespace                                                                       \
    {                                                                               \
    [[maybe_unused]] const auto EACP_STATE_CAT(eacpEvent_, __LINE__) = []           \
    {                                                                               \
        ::eacp::Graphics::Detail::registerEvent<__VA_ARGS__>(#name);                \
        return 0;                                                                   \
    }();                                                                            \
    }
