#pragma once

#include <array>
#include <cstdint>

namespace eacp::GPU
{
// Overflow saturates to infinity; NaN stays NaN.
std::uint16_t halfFromFloat(float value);
float halfToFloat(std::uint16_t bits);

// Host side of InputBuffer::readBFloat16 and packBFloat16x2, bit for bit.
std::uint16_t bfloat16FromFloat(float value);
float bfloat16ToFloat(std::uint16_t bits);

// Host side of InputBuffer::readInt8, readInt8x4 and readInt4x8: element zero
// in the low bits; out-of-range values wrap, as packInt8x4 does in a shader.
std::uint32_t int8x4FromBytes(const std::array<std::int8_t, 4>& values);
std::uint32_t uint8x4FromBytes(const std::array<std::uint8_t, 4>& values);
std::int8_t int8x4ToByte(std::uint32_t word, int index);
std::uint8_t uint8x4ToByte(std::uint32_t word, int index);

std::uint32_t int4x8FromNibbles(const std::array<std::int8_t, 8>& values);
std::uint32_t uint4x8FromNibbles(const std::array<std::uint8_t, 8>& values);
std::int8_t int4x8ToNibble(std::uint32_t word, int index);
std::uint8_t uint4x8ToNibble(std::uint32_t word, int index);
} // namespace eacp::GPU
