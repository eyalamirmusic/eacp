#pragma once

#include "Keyboard.h"

#include <optional>

namespace eacp::Graphics::Detail
{
// The code Window::isKeyPressed takes for a KeyCode, or nothing where the
// platform has no key behind it. Each Keyboard-<Platform> file defines it.
std::optional<uint16_t> windowKeyCodeFor(uint16_t keyCode);
} // namespace eacp::Graphics::Detail
