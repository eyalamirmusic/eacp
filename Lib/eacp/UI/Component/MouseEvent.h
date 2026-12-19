#pragma once

#include "../Common.h"

#include <eacp/Graphics/View/View.h>

namespace eacp::UI
{
// Positions are in the receiving component's local coordinates.
struct MouseEvent
{
    Point position;
    Point downPosition;

    // In points.
    Point delta;

    // In device units, with no acceleration curve.
    Point rawDelta;

    // 0 to 1; 1 where the device has none.
    float pressure = 1.0f;

    // Wheel and magnify events only.
    eacp::Graphics::ScrollPhase scrollPhase = eacp::Graphics::ScrollPhase::None;

    eacp::Graphics::MouseButton button = eacp::Graphics::MouseButton::Left;
    eacp::Graphics::ModifierKeys modifiers;
    int clickCount = 1;

    // Wheel events only. Positive y moves content toward the start; natural
    // scrolling already applied. In points if `preciseWheel`, else lines.
    Point wheelDelta;
    bool preciseWheel = false;

    // Magnify events only: multiply the current zoom by it; above 1 zooms in.
    float magnifyScale = 1.0f;

    bool fromTouch = false;

    // Seconds on the platform's input clock; only differences are meaningful.
    double timestamp = 0.0;

    // A right-click, or a Control-click on macOS.
    bool isPopupMenu() const
    {
        return eacp::Graphics::isPopupMenuClick(button, modifiers);
    }
};
} // namespace eacp::UI
