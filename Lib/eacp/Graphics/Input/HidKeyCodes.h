#pragma once

#include <cstdint>

namespace eacp::Graphics
{

// A USB HID keyboard usage (a GCKeyCode); KeyCode::Unknown outside the table.
std::uint16_t keyCodeFromHidUsage(std::uint32_t usage);

} // namespace eacp::Graphics
