#include "Window.h"

#include "LinuxWindowNative-Linux.h"
#include "LinuxWindowSystem-Linux.h"
#include "WaylandWindow-Linux.h"
#include "X11Connection-Linux.h"
#include "X11Window-Linux.h"

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Singleton.h>

#include <unordered_map>

namespace eacp::Graphics
{
namespace
{
// Never destroyed.
std::unordered_map<Window*, LinuxWindowNative*>& linuxWindowNatives()
{
    return Singleton::getImmortal<std::unordered_map<Window*, LinuxWindowNative*>>();
}

std::unique_ptr<LinuxWindowNative> makeWindowNative(const WindowOptions& options,
                                                    WindowEvents& events)
{
    if (Platform::isDLL())
        Threads::attachCurrentThreadAsMain();

    switch (linuxPreferredWindowSystem())
    {
        case LinuxWindowSystem::Wayland:
            return makeWaylandWindowNative(options, events);

        case LinuxWindowSystem::X11:
            if (x11Connection() != nullptr)
                return makeX11WindowNative(options, events);

            break;

        case LinuxWindowSystem::None:
            break;
    }

    return makeHeadlessWindowNative(options, events);
}
} // namespace

struct Window::Native
{
    Native(const WindowOptions& options, WindowEvents& events)
        : native(makeWindowNative(options, events))
    {
    }

    std::unique_ptr<LinuxWindowNative> native;
};

LinuxWindowNative& linuxWindowNative(Window& window)
{
    return *linuxWindowNatives().at(&window);
}

Window::Window(const WindowOptions& optionsToUse)
    : options(optionsToUse)
    , impl(optionsToUse, events)
{
    linuxWindowNatives()[this] = impl->native.get();
}

Window::~Window()
{
    linuxWindowNatives().erase(this);
}

void Window::setTitle(const std::string& title)
{
    impl->native->setTitle(title);
}

// The wl_surface on Wayland; the xcb_window_t as a pointer on X11.
void* Window::getHandle()
{
    return impl->native->getHandle();
}

void* Window::getContentViewHandle()
{
    return impl->native->getContentViewHandle();
}

void Window::setContentView(View& view)
{
    contentLink.attach(&view, this);
    impl->native->setContentView(&view);
}

// Shows the window; raising it is the window system's call.
void Window::toFront()
{
    impl->native->setVisible(true);
}

void Window::setVisible(bool visible)
{
    impl->native->setVisible(visible);
}

void Window::minimize()
{
    impl->native->minimize();
}

void Window::toggleMaximize()
{
    impl->native->toggleMaximize();
}

void Window::setFullScreen(bool shouldBeFullScreen)
{
    impl->native->setFullScreen(shouldBeFullScreen);
}

bool Window::isFullScreen() const
{
    return impl->native->isFullScreen();
}

bool Window::isVisible()
{
    return impl->native->isVisible();
}

Point Window::getPosition() const
{
    return impl->native->getPosition();
}

void Window::setPosition(Point position)
{
    impl->native->setPosition(position);
}

// Excludes the menu bar.
Point Window::getSize() const
{
    return impl->native->getState().getContentSize();
}

void Window::setSize(Point size)
{
    auto& state = impl->native->getState();
    impl->native->setSize(state.surfaceSizeFor(options.effectiveSize(size)));
}

void Window::setMouseLocked(bool locked)
{
    impl->native->setMouseLocked(locked);
}

bool Window::isMouseLocked() const
{
    return impl->native->isMouseLocked();
}

// `nativeKeyCode` is an evdev keycode.
bool Window::isKeyPressed(uint16_t nativeKeyCode) const
{
    return impl->native->isKeyPressed(nativeKeyCode);
}

ModifierKeys Window::getModifiers() const
{
    return impl->native->getModifiers();
}

} // namespace eacp::Graphics
