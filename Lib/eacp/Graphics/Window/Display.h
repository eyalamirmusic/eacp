#pragma once

#include "../Primitives/Primitives.h"

namespace eacp::Graphics
{
// In points, from the primary display's top-left: the space of
// WindowOptions::initialPosition and width/height.
struct Display
{
    // Menu bar and taskbar included.
    Rect frame;

    // The frame less the menu bar, Dock, taskbar and appbars.
    Rect workArea;

    // Pixels per point.
    float backingScale = 1.f;
};

// The display with the menu bar on macOS, the primary one on Windows. Under
// headless, or when the platform reports nothing, 1280x800 at scale 1.
Display primaryDisplay();

// True on iOS and Android, false on a desktop even with a touch screen. On
// the web, whether `(pointer: coarse)` matches, asked each call.
bool primaryPointerIsTouch();
} // namespace eacp::Graphics
