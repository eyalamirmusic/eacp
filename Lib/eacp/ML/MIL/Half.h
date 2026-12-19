#pragma once

#include "../Common.h"

#include <cstdint>

namespace eacp::ML
{
// Rounds to nearest even.
std::uint16_t floatToHalf(float value);
float halfToFloat(std::uint16_t bits);

void appendHalf(Vector<std::uint8_t>& bytes, float value);
Vector<std::uint8_t> halfBytes(Span<const float> values);
} // namespace eacp::ML
