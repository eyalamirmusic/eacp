#include "Window.h"
#include "../Graphics/Keyboard.h"

#include <eacp/Core/App/App.h>

#include <algorithm>

namespace eacp::Graphics
{
Callback WindowOptions::effectiveOnQuit() const
{
    if (onQuit)
        return onQuit;
    return isPrimary ? Callback {[] { Apps::quit(); }} : Callback {[] {}};
}

bool WindowOptions::effectiveAllowsFullScreen() const
{
    return allowsFullScreen.value_or(!hasAspectRatio());
}

bool WindowOptions::hasAspectRatio() const
{
    return aspectRatio && aspectRatio->x > 0.f && aspectRatio->y > 0.f;
}

SizeConstraint WindowOptions::effectiveSizeConstraint() const
{
    auto willResize = onWillResize;
    auto custom = sizeConstraint;
    auto lock = AspectRatioLock {aspectRatio.value_or(Point {})};

    return [willResize, custom, lock](const ResizeRequest& request)
    {
        auto newWidth = (int) request.size.x;
        auto newHeight = (int) request.size.y;
        willResize(newWidth, newHeight);

        auto size = custom({{(float) newWidth, (float) newHeight}, request.axis});
        return lock({size, request.axis});
    };
}

Point WindowOptions::effectiveInitialSize() const
{
    return effectiveSizeConstraint()(
        {{(float) width, (float) height}, ResizeAxis::Both});
}

Point WindowOptions::effectiveSize(Point size) const
{
    auto floored = Point {std::max(size.x, (float) minWidth),
                          std::max(size.y, (float) minHeight)};

    return effectiveSizeConstraint()({floored, ResizeAxis::Both});
}

Window::ContentViewLink::~ContentViewLink()
{
    attach(nullptr, nullptr);
}

void Window::ContentViewLink::attach(View* view, Window* window)
{
    if (contentView != nullptr)
        contentView->ownerWindow = nullptr;

    contentView = view;

    if (contentView != nullptr)
        contentView->ownerWindow = window;
}

Window::Window(View& view, const WindowOptions& optionsToUse)
    : Window(optionsToUse)
{
    setContentView(view);
}

void Window::setStatusBar(SystemStatusBar statusBar)
{
    options.statusBar = statusBar;
    systemChromeChanged(false);
}

SystemStatusBar Window::getStatusBar() const
{
    return options.statusBar;
}

void Window::setHomeIndicatorAutoHidden(bool autoHidden)
{
    options.homeIndicatorAutoHidden = autoHidden;
    systemChromeChanged(false);
}

bool Window::isHomeIndicatorAutoHidden() const
{
    return options.homeIndicatorAutoHidden;
}

void Window::setSystemGestureDeferredEdges(ScreenEdges edges)
{
    options.deferredSystemGestureEdges = edges;
    systemChromeChanged(false);
}

ScreenEdges Window::getSystemGestureDeferredEdges() const
{
    return options.deferredSystemGestureEdges;
}

void Window::setSupportedOrientations(InterfaceOrientations orientations)
{
    options.supportedOrientations = orientations;
    systemChromeChanged(true);
}

InterfaceOrientations Window::getSupportedOrientations() const
{
    return options.supportedOrientations;
}

void Window::lockOrientationToCurrent()
{
    if (auto current = getInterfaceOrientation())
        setSupportedOrientations({*current});
}

void WindowInputListener::windowKeyEvent(const KeyEvent&) {}
void WindowInputListener::windowMouseEvent(const MouseEvent&) {}
void WindowInputListener::windowActivationChanged(bool) {}

void WindowInputTap::addListener(WindowInputListener& listener)
{
    listeners.addIfNotThere(&listener);
}

void WindowInputTap::removeListener(WindowInputListener& listener)
{
    auto match = [&listener](WindowInputListener* candidate)
    { return candidate == &listener; };

    std::erase_if(listeners.getVector(), match);
}

void WindowInputTap::keyEvent(const KeyEvent& event) const
{
    for (auto* listener: listeners)
        listener->windowKeyEvent(event);
}

void WindowInputTap::mouseEvent(const MouseEvent& event) const
{
    for (auto* listener: listeners)
        listener->windowMouseEvent(event);
}

void WindowInputTap::activationChanged(bool isKey)
{
    active = isKey;

    for (auto* listener: listeners)
        listener->windowActivationChanged(isKey);
}

bool Window::isShiftPressed() const
{
    return getModifiers().shift;
}

bool Window::isControlPressed() const
{
    return getModifiers().control;
}

bool Window::isAltPressed() const
{
    return getModifiers().alt;
}

bool Window::isCommandPressed() const
{
    return getModifiers().command;
}
} // namespace eacp::Graphics
