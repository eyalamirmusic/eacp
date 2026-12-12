#pragma once

#include "GameInputQueue.h"

#include <emscripten/html5.h>

#include <bitset>
#include <string_view>

namespace eacp::Graphics
{

struct WebGamepadState
{
    std::bitset<GamepadState::buttonCount> buttons;
    Array<float, GamepadState::axisCount> axes {};
};

// A Gamepad API reading on the W3C standard layout: buttons 0-3 the faces by
// position, 4/5 the shoulders, 6/7 the analog triggers, 8 Back, 9 Start,
// 10/11 the stick clicks, 12-15 the d-pad, 16 Home; axes 0/1 and 2/3 the
// sticks, y flipped up.
WebGamepadState webGamepadState(const EmscriptenGamepadEvent& pad);

// Only a pad the browser maps to the standard layout is taken; any other
// mapping is a raw device order with nothing to say which control is which.
bool isWebStandardGamepad(const EmscriptenGamepadEvent& pad);

// From the vendor id Chrome ("Vendor: 054c") or Firefox ("54c-ce6-...") puts
// in Gamepad.id, else from the product name.
GamepadFamily webGamepadFamily(std::string_view id);

// The queue drops the buttons that did not change.
void pushWebGamepadState(GameInputQueue& queue,
                         int id,
                         const WebGamepadState& state,
                         double time);

} // namespace eacp::Graphics
