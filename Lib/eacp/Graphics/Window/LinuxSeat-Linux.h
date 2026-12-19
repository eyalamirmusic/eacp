#pragma once

#include "../Graphics/Keyboard.h"
#include "../Primitives/Primitives.h"

#include <string>

// Seat queries that need no window, answered by Wayland and X11 alike.

namespace eacp::Graphics
{
struct LinuxWindowSurface;

class LinuxSeat
{
public:
    virtual ~LinuxSeat() = default;

    // Polled keyboard state, in the native (evdev) unit.
    virtual bool isKeyPressed(uint32_t evdevCode) const = 0;
    virtual Vector<uint32_t> getPressedCodes() const = 0;
    virtual ModifierKeys getModifiers() const = 0;

    // What the key types on the current layout with no modifiers, with or
    // without focus.
    virtual std::string characterForCode(uint32_t evdevCode) const = 0;

    // Null while the keys are going somewhere that is not ours.
    virtual LinuxWindowSurface* getKeyboardFocus() const = 0;

    bool hasKeyboardFocus() const;

    // Null and {} until the pointer has entered a window of ours.
    virtual LinuxWindowSurface* getPointerWindow() const = 0;
    virtual Point getPointerPosition() const = 0;

    virtual void refreshCursor() = 0;
};
} // namespace eacp::Graphics
