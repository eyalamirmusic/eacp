#pragma once

#include "Keyboard.h"

#include <optional>

namespace eacp::Graphics::Detail
{
// Empty where the platform has no such key.
std::optional<uint16_t> windowKeyCodeFor(uint16_t keyCode);
} // namespace eacp::Graphics::Detail
