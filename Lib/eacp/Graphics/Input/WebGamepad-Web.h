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

// For a pad on the W3C standard layout only.
WebGamepadState webGamepadState(const EmscriptenGamepadEvent& pad);

bool isWebStandardGamepad(const EmscriptenGamepadEvent& pad);

GamepadFamily webGamepadFamily(std::string_view gamepadId);

void pushWebGamepadState(GameInputQueue& queue,
                         int id,
                         const WebGamepadState& state,
                         double time);

} // namespace eacp::Graphics
