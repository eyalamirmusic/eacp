#include "Window.h"

// Every platform but iOS: no status bar, home indicator or orientation of the
// window's own to act on. The setters in Window.cpp still keep the values.

namespace eacp::Graphics
{
SystemChromeSupport getSystemChromeSupport()
{
    return {};
}

void Window::systemChromeChanged(bool) {}

std::optional<InterfaceOrientation> Window::getInterfaceOrientation() const
{
    return {};
}
} // namespace eacp::Graphics
