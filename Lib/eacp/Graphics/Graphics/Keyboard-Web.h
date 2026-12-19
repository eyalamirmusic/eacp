#pragma once

#include "Keyboard.h"

#include <string_view>

namespace eacp::Graphics
{
// KeyCode::Unknown for a code outside the table.
uint16_t webKeyCodeFromCode(std::string_view code);

// Empty for a KeyCode with no DOM code behind it.
std::string_view webCodeFromKeyCode(uint16_t keyCode);

// Shift 1, Control 2, Alt 4, Meta 8, which is how Window-Web.js packs them.
ModifierKeys webModifiersFromMask(int mask);

// `key` is KeyboardEvent.key.
KeyEvent webKeyEvent(bool down,
                     std::string_view code,
                     std::string_view key,
                     int modifierMask,
                     bool isRepeat,
                     double timestampMs);

void webKeyboardEvent(const KeyEvent& event);

// The page lost focus: no key up will come for what is held.
void webKeyboardReset();
} // namespace eacp::Graphics
