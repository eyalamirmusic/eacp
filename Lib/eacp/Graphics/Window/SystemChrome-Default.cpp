#include "Window.h"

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
