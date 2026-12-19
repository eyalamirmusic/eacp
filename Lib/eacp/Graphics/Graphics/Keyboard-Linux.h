#pragma once

#include "Keyboard.h"

// An evdev keycode is a Wayland seat's keycode, or an X11 or xkb keycode minus 8.

namespace eacp::Graphics
{
// KeyCode::Unknown for a key outside the table.
uint16_t linuxKeyCodeFromEvdev(uint32_t evdevCode);

// Zero for a KeyCode with no evdev key behind it.
uint32_t linuxEvdevFromKeyCode(uint16_t keyCode);
} // namespace eacp::Graphics
