#pragma once

#include "SystemAppearance.h"

#include <eacp/Core/Utils/Broadcaster.h>
#include <eacp/Core/Utils/Singleton.h>

#include <utility>

namespace eacp::Graphics
{
// Turns "the appearance may have changed" into one call per real change.
class SystemAppearanceChanges
{
public:
    using ChangeCallback = SystemAppearanceObserver::ChangeCallback;

    SystemAppearanceChanges(bool isDarkNow, const ChangeCallback& onChangeToUse)
        : isDark(isDarkNow)
        , onChange(onChangeToUse)
    {
    }

    void update(bool isDarkNow)
    {
        if (std::exchange(isDark, isDarkNow) != isDarkNow)
            onChange(isDarkNow);
    }

private:
    bool isDark;
    ChangeCallback onChange;
};

// Triggered on the main thread by the native windows and views that hear the
// system announce an appearance, which may be the one already in force.
inline Broadcaster& systemAppearanceAnnouncements()
{
    return Singleton::getImmortal<Broadcaster>();
}
} // namespace eacp::Graphics
