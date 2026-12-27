#pragma once

#include <array>
#include <cstdint>
#include <limits>

// The C++ twins of the eacp* shader helpers, in float32 with no contraction.
// Where the dialects disagree they follow Metal; shift amounts are modulo 32.

namespace eacp::GPU::CpuCompute
{
using HelperFloat2 = std::array<float, 2>;
using HelperFloat4 = std::array<float, 4>;
using HelperInt4 = std::array<std::int32_t, 4>;
using HelperUInt4 = std::array<std::uint32_t, 4>;

// Integer division truncates towards zero. A divisor of zero gives zero, and the
// least Int over -1 is itself, with no remainder.
constexpr std::uint32_t divideUnsigned(std::uint32_t a, std::uint32_t b)
{
    return b != 0u ? a / b : 0u;
}

constexpr std::uint32_t remainderUnsigned(std::uint32_t a, std::uint32_t b)
{
    return b != 0u ? a % b : 0u;
}

constexpr bool overflowsDivision(std::int32_t a, std::int32_t b)
{
    return a == std::numeric_limits<std::int32_t>::min() && b == -1;
}

constexpr std::int32_t divideSigned(std::int32_t a, std::int32_t b)
{
    if (b == 0)
        return 0;

    return overflowsDivision(a, b) ? a : a / b;
}

constexpr std::int32_t remainderSigned(std::int32_t a, std::int32_t b)
{
    return b == 0 || overflowsDivision(a, b) ? 0 : a % b;
}

// Narrowing rounds to nearest even, subnormals and ties included, overflowing
// to infinity; a NaN stays a quiet NaN of its sign.
float widenHalf(std::uint16_t bits);
std::uint16_t narrowToHalf(float value);

// The same conversions over rows of float bits, bit for bit. A half to widen is
// the low sixteen bits of its word, the rest ignored.
void widenHalves(std::uint32_t* words, int count);
void narrowToHalves(std::uint16_t* out, const std::uint32_t* words, int count);
void roundToHalves(std::uint32_t* words, int count);

// Abramowitz & Stegun 7.1.26, as the shader computes it.
float errorFunction(float x);

// The same polynomial times exp(-x*x), not 1 - errorFunction(x).
float complementaryErrorFunction(float x);

// The tanh a kernel evaluates, which is exactly +-1 well before |x| = 10.
float saturatingTanh(float x);

HelperFloat2 unpackHalf2(std::uint32_t bits);
std::uint32_t packHalf2(HelperFloat2 values);
float readHalf(std::uint32_t bits, std::uint32_t parity);

HelperFloat2 unpackBFloat16x2(std::uint32_t bits);
std::uint32_t packBFloat16x2(HelperFloat2 values);
float readBFloat16(std::uint32_t bits, std::uint32_t parity);

float readInt8(std::uint32_t bits, std::uint32_t byteIndex);
float readUInt8(std::uint32_t bits, std::uint32_t byteIndex);

HelperFloat4 unpackInt8x4(std::uint32_t bits);
HelperFloat4 unpackUInt8x4(std::uint32_t bits);

// Four nibbles of the low sixteen bits.
HelperFloat4 unpackInt4x4(std::uint32_t bits);
HelperFloat4 unpackUInt4x4(std::uint32_t bits);

// The low eight bits of each component, .x lowest: wraps, never saturates.
std::uint32_t packInt8x4(HelperInt4 values);
std::uint32_t packUInt8x4(HelperUInt4 values);

// narrowToHalf then widenHalf.
float quantizeToF16(float value);

// Clamped, scaled, floor(0.5 + scaled), .x lowest; a NaN packs as the low end.
std::uint32_t packUnorm8x4(HelperFloat4 values);
std::uint32_t packSnorm8x4(HelperFloat4 values);
std::uint32_t packUnorm16x2(HelperFloat2 values);
std::uint32_t packSnorm16x2(HelperFloat2 values);

// Each field over its scale; a signed one no lower than -1.
HelperFloat4 unpackUnorm8x4(std::uint32_t bits);
HelperFloat4 unpackSnorm8x4(std::uint32_t bits);
HelperFloat2 unpackUnorm16x2(std::uint32_t bits);
HelperFloat2 unpackSnorm16x2(std::uint32_t bits);

// WGSL's answers: 32 leading or trailing zeros in a zero, all ones for a
// first bit that is not there, an Int's leading bit the first unlike its sign.
std::uint32_t countOneBits(std::uint32_t value);
std::uint32_t reverseBits(std::uint32_t value);
std::uint32_t countLeadingZeros(std::uint32_t value);
std::uint32_t countTrailingZeros(std::uint32_t value);
std::uint32_t firstLeadingBit(std::uint32_t value);
std::int32_t firstLeadingBit(std::int32_t value);
std::uint32_t firstTrailingBit(std::uint32_t value);

// The offset is clamped to 32 and the count to 32 - offset; a zero count
// extracts zero and inserts nothing.
std::uint32_t
    extractBits(std::uint32_t value, std::uint32_t offset, std::uint32_t count);
std::int32_t
    extractBits(std::int32_t value, std::uint32_t offset, std::uint32_t count);
std::uint32_t insertBits(std::uint32_t value,
                         std::uint32_t newBits,
                         std::uint32_t offset,
                         std::uint32_t count);
} // namespace eacp::GPU::CpuCompute
