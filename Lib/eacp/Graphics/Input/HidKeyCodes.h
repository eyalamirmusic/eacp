#pragma once

#include <cstdint>

namespace eacp::Graphics
{

// USB HID keyboard usages (usage page 0x07), which is what a GCKeyCode is, to
// the framework's KeyCodes. KeyCode::Unknown for a usage outside the table.
std::uint16_t keyCodeFromHidUsage(std::uint32_t usage);

} // namespace eacp::Graphics
