#pragma once

#include "../Common.h"

#include <functional>

namespace eacp::Graphics
{
// The live setting at call time; always false on Linux.
bool isSystemDarkMode();

// Calls back when isSystemDarkMode() changes, with its new value. Main thread
// only, the callback included, which must not destroy the observer. iOS needs a
// View on screen and Windows a Window; never calls back on Linux, Android or
// the web.
class SystemAppearanceObserver
{
public:
    using ChangeCallback = std::function<void(bool isDark)>;

    explicit SystemAppearanceObserver(const ChangeCallback& onChange);

private:
    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::Graphics
