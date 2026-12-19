#pragma once

#include "KeyForwarding.h"
#include "../View/View.h"

namespace eacp::Graphics
{

// A View that somebody else's native view is parented into. Destroying it
// takes down the container only: detach the foreign content first.
class NativeChildSurface : public View
{
public:
    NativeChildSurface();
    ~NativeChildSurface() override;

    // An NSView* on macOS, a child HWND on Windows, an X11 window id on Linux
    // (null in a Wayland window). Null until the view is in a Window or an
    // EmbeddedView on Windows and Linux: ask from onAttached(), not a
    // constructor.
    void* getNativeParentHandle();

    // Call after an ancestor moves this view without resizing it (Windows).
    void refreshPlacement();

    // Native pixels per point of the container; 1 while in no window.
    float backingScale() const;

    std::function<void(float)> onBackingScaleChanged = [](float) {};

    void resized() override;
    void visibilityChanged(bool nowVisible) override;
    void backingScaleChanged() override;

    // Not called on Linux.
    std::function<bool(const NativeKeyEvent&)> onUnhandledKey =
        [](const NativeKeyEvent&) { return false; };

private:
    float currentBackingScale() const;
    void reportBackingScale();

    mutable float reportedScale = 0.f;

    struct Native;
    Pimpl<Native> impl;
};

} // namespace eacp::Graphics
