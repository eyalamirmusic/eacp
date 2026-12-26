#include "Helpers.h"
#include "Lanes.h"
#include "SimdMath.h"

#include <bit>
#include <cmath>

namespace eacp::GPU::CpuCompute
{
namespace
{
std::uint32_t helperShiftedDown(std::uint32_t bits, std::uint32_t amount)
{
    return bits >> (amount & 31u);
}

std::uint32_t helperHalfSign(std::uint32_t floatBits)
{
    return (floatBits >> 16u) & 0x8000u;
}

std::uint16_t helperSubnormalHalf(std::uint32_t magnitude)
{
    auto exponent = magnitude >> 23u;
    auto mantissa = (magnitude & 0x7fffffu) | 0x800000u;
    auto shift = 126u - exponent;
    auto quotient = mantissa >> shift;
    auto remainder = mantissa & ((1u << shift) - 1u);
    auto halfway = 1u << (shift - 1u);
    auto roundsUp =
        remainder > halfway || (remainder == halfway && (quotient & 1u) != 0u);

    return static_cast<std::uint16_t>(quotient + (roundsUp ? 1u : 0u));
}

constexpr std::int32_t helperFloatInfinity = 0x7f800000;
constexpr std::int32_t helperLeastNaN = helperFloatInfinity + 1;
constexpr std::int32_t helperLeastNormalHalf = 0x38800000;
constexpr std::int32_t helperHalfOverflow = 0x477ff000;

std::int32_t helperMagnitude(std::uint32_t floatBits)
{
    return static_cast<std::int32_t>(floatBits & 0x7fffffffu);
}

// Branch-free. Neither magnitude nor limit may be negative.
std::int32_t helperSelectBelow(std::int32_t magnitude,
                               std::int32_t limit,
                               std::int32_t whenBelow,
                               std::int32_t otherwise)
{
    auto below = (magnitude - limit) >> 31;
    return (whenBelow & below) | (otherwise & ~below);
}

// The low bits of the sum count units of 2^-24, rounded to nearest even.
float helperSubnormalSum(std::int32_t magnitude)
{
    return std::bit_cast<float>(magnitude) + 0.5f;
}

std::uint32_t helperWidenedHalf(std::uint32_t half)
{
    auto magnitude = static_cast<std::int32_t>(half & 0x7fffu);
    auto units = static_cast<float>(magnitude) * 0x1p-24f;
    auto subnormal = std::bit_cast<std::int32_t>(units);
    auto shifted = magnitude << 13;
    auto normal = shifted + 0x38000000;
    auto special = shifted | helperFloatInfinity;
    auto finite = helperSelectBelow(magnitude, 0x400, subnormal, normal);
    auto widened = helperSelectBelow(magnitude, 0x7c00, finite, special);

    return ((half & 0x8000u) << 16u) | static_cast<std::uint32_t>(widened);
}

std::uint32_t helperNarrowedHalf(std::uint32_t floatBits)
{
    auto magnitude = helperMagnitude(floatBits);
    auto sum = helperSubnormalSum(magnitude);
    auto subnormal = std::bit_cast<std::int32_t>(sum) - 0x3f000000;
    auto rebiased = magnitude - 0x38000000;
    auto normal = (rebiased + 0xfff + ((rebiased >> 13) & 1)) >> 13;
    auto nan = 0x7e00 | ((magnitude >> 13) & 0x3ff);
    auto finite =
        helperSelectBelow(magnitude, helperLeastNormalHalf, subnormal, normal);
    auto number = helperSelectBelow(magnitude, helperHalfOverflow, finite, 0x7c00);
    auto narrowed = helperSelectBelow(magnitude, helperLeastNaN, number, nan);

    return helperHalfSign(floatBits) | static_cast<std::uint32_t>(narrowed);
}

std::uint32_t helperRoundedToHalf(std::uint32_t floatBits)
{
    constexpr auto keptBits = 0x7fffe000;

    auto magnitude = helperMagnitude(floatBits);
    auto units = helperSubnormalSum(magnitude) - 0.5f;
    auto subnormal = std::bit_cast<std::int32_t>(units);
    auto tieBreak = (floatBits >> 13u) & 1u;
    auto roundedUp = static_cast<std::int32_t>(floatBits + 0xfffu + tieBreak);
    auto normal = roundedUp & keptBits;
    auto nan = (magnitude & keptBits) | 0x400000;
    auto finite =
        helperSelectBelow(magnitude, helperLeastNormalHalf, subnormal, normal);
    auto number = helperSelectBelow(
        magnitude, helperHalfOverflow, finite, helperFloatInfinity);
    auto rounded = helperSelectBelow(magnitude, helperLeastNaN, number, nan);

    return (floatBits & 0x80000000u) | static_cast<std::uint32_t>(rounded);
}

float helperErfTail(float a)
{
    auto t = 1.0f / (1.0f + 0.3275911f * a);
    return t
           * (0.254829592f
              + t
                    * (-0.284496736f
                       + t
                             * (1.421413741f
                                + t * (-1.453152027f + t * 1.061405429f))))
           * std::exp(-a * a);
}

float helperSignedByte(std::uint32_t byte)
{
    return static_cast<float>(byte ^ 0x80u) - 128.0f;
}

float helperSignedNibble(std::uint32_t nibble)
{
    return static_cast<float>(nibble ^ 0x8u) - 8.0f;
}

std::uint32_t helperUnorm(float value, float scale)
{
    auto clamped = Lanes::minimum(Lanes::maximum(value, 0.0f), 1.0f);
    return static_cast<std::uint32_t>(std::floor(0.5f + scale * clamped));
}

std::uint32_t helperSnorm(float value, float scale, std::uint32_t mask)
{
    auto clamped = Lanes::minimum(Lanes::maximum(value, -1.0f), 1.0f);
    auto code = static_cast<std::int32_t>(std::floor(0.5f + scale * clamped));
    return static_cast<std::uint32_t>(code) & mask;
}

float helperSignedHalfWord(std::uint32_t field)
{
    return static_cast<float>(field ^ 0x8000u) - 32768.0f;
}

float helperSnormValue(float code, float scale)
{
    return Lanes::maximum(code / scale, -1.0f);
}

struct HelperBitField
{
    std::uint32_t offset = 0;
    std::uint32_t count = 0;
};

HelperBitField helperClampedField(std::uint32_t offset, std::uint32_t count)
{
    auto clampedOffset = offset < 32u ? offset : 32u;
    auto room = 32u - clampedOffset;
    return {clampedOffset, count < room ? count : room};
}
} // namespace

float widenHalf(std::uint16_t bits)
{
    auto sign = static_cast<std::uint32_t>(bits & 0x8000u) << 16u;
    auto exponent = (bits >> 10u) & 0x1fu;
    auto mantissa = static_cast<std::uint32_t>(bits & 0x3ffu);

    if (exponent == 0u)
    {
        auto magnitude = static_cast<float>(mantissa) * 0x1p-24f;
        return std::bit_cast<float>(std::bit_cast<std::uint32_t>(magnitude) | sign);
    }

    if (exponent == 0x1fu)
        return std::bit_cast<float>(sign | 0x7f800000u | (mantissa << 13u));

    return std::bit_cast<float>(sign | ((exponent + 112u) << 23u)
                                | (mantissa << 13u));
}

std::uint16_t narrowToHalf(float value)
{
    auto bits = std::bit_cast<std::uint32_t>(value);
    auto sign = helperHalfSign(bits);
    auto magnitude = bits & 0x7fffffffu;

    if (magnitude > 0x7f800000u)
        return static_cast<std::uint16_t>(sign | 0x7e00u
                                          | ((magnitude >> 13u) & 0x3ffu));

    // 65520.0f, the tie between 65504 and infinity, rounds to infinity.
    if (magnitude >= 0x477ff000u)
        return static_cast<std::uint16_t>(sign | 0x7c00u);

    if (magnitude >= 0x38800000u)
    {
        auto rebiased = magnitude - 0x38000000u;
        auto rounded = rebiased + 0xfffu + ((rebiased >> 13u) & 1u);
        return static_cast<std::uint16_t>(sign | (rounded >> 13u));
    }

    if (magnitude < 0x33000000u)
        return static_cast<std::uint16_t>(sign);

    return static_cast<std::uint16_t>(sign | helperSubnormalHalf(magnitude));
}

void widenHalves(std::uint32_t* words, int count)
{
    for (auto lane = 0; lane < count; ++lane)
        words[lane] = helperWidenedHalf(words[lane]);
}

void narrowToHalves(std::uint16_t* out, const std::uint32_t* words, int count)
{
    for (auto lane = 0; lane < count; ++lane)
        out[lane] = static_cast<std::uint16_t>(helperNarrowedHalf(words[lane]));
}

void roundToHalves(std::uint32_t* words, int count)
{
    for (auto lane = 0; lane < count; ++lane)
        words[lane] = helperRoundedToHalf(words[lane]);
}

float errorFunction(float x)
{
    auto a = std::fabs(x);
    auto e = 1.0f - helperErfTail(a);
    return a == 0.0f ? x : (x < 0.0f ? -e : e);
}

float complementaryErrorFunction(float x)
{
    auto a = std::fabs(x);
    auto e = helperErfTail(a);
    return a == 0.0f ? 1.0f : (x < 0.0f ? 2.0f - e : e);
}

float saturatingTanh(float x)
{
    auto lane = std::bit_cast<Word>(x);
    SimdMath::tanh(&lane, &lane, 1);
    return std::bit_cast<float>(lane);
}

HelperFloat2 unpackHalf2(std::uint32_t bits)
{
    return {widenHalf(static_cast<std::uint16_t>(bits)),
            widenHalf(static_cast<std::uint16_t>(bits >> 16u))};
}

std::uint32_t packHalf2(HelperFloat2 values)
{
    return static_cast<std::uint32_t>(narrowToHalf(values[0]))
           | (static_cast<std::uint32_t>(narrowToHalf(values[1])) << 16u);
}

float readHalf(std::uint32_t bits, std::uint32_t parity)
{
    return widenHalf(
        static_cast<std::uint16_t>(helperShiftedDown(bits, 16u * parity)));
}

HelperFloat2 unpackBFloat16x2(std::uint32_t bits)
{
    return {std::bit_cast<float>(bits << 16u),
            std::bit_cast<float>(bits & 0xffff0000u)};
}

std::uint32_t packBFloat16x2(HelperFloat2 values)
{
    auto low = std::bit_cast<std::uint32_t>(values[0]);
    auto high = std::bit_cast<std::uint32_t>(values[1]);
    auto lowIsNaN = (low & 0x7fffffffu) > 0x7f800000u;
    auto highIsNaN = (high & 0x7fffffffu) > 0x7f800000u;
    low = lowIsNaN ? (low | 0x400000u) : (low + 0x7fffu + ((low >> 16u) & 1u));
    high = highIsNaN ? (high | 0x400000u) : (high + 0x7fffu + ((high >> 16u) & 1u));
    return (low >> 16u) | (high & 0xffff0000u);
}

float readBFloat16(std::uint32_t bits, std::uint32_t parity)
{
    return std::bit_cast<float>(helperShiftedDown(bits, 16u * parity) << 16u);
}

float readInt8(std::uint32_t bits, std::uint32_t byteIndex)
{
    return helperSignedByte(helperShiftedDown(bits, 8u * byteIndex) & 0xffu);
}

float readUInt8(std::uint32_t bits, std::uint32_t byteIndex)
{
    return static_cast<float>(helperShiftedDown(bits, 8u * byteIndex) & 0xffu);
}

HelperFloat4 unpackInt8x4(std::uint32_t bits)
{
    return {helperSignedByte(bits & 0xffu),
            helperSignedByte((bits >> 8u) & 0xffu),
            helperSignedByte((bits >> 16u) & 0xffu),
            helperSignedByte((bits >> 24u) & 0xffu)};
}

HelperFloat4 unpackUInt8x4(std::uint32_t bits)
{
    return {static_cast<float>(bits & 0xffu),
            static_cast<float>((bits >> 8u) & 0xffu),
            static_cast<float>((bits >> 16u) & 0xffu),
            static_cast<float>((bits >> 24u) & 0xffu)};
}

HelperFloat4 unpackInt4x4(std::uint32_t bits)
{
    return {helperSignedNibble(bits & 0xfu),
            helperSignedNibble((bits >> 4u) & 0xfu),
            helperSignedNibble((bits >> 8u) & 0xfu),
            helperSignedNibble((bits >> 12u) & 0xfu)};
}

HelperFloat4 unpackUInt4x4(std::uint32_t bits)
{
    return {static_cast<float>(bits & 0xfu),
            static_cast<float>((bits >> 4u) & 0xfu),
            static_cast<float>((bits >> 8u) & 0xfu),
            static_cast<float>((bits >> 12u) & 0xfu)};
}

std::uint32_t packInt8x4(HelperInt4 values)
{
    return static_cast<std::uint32_t>(values[0] & 0xff)
           | (static_cast<std::uint32_t>(values[1] & 0xff) << 8u)
           | (static_cast<std::uint32_t>(values[2] & 0xff) << 16u)
           | (static_cast<std::uint32_t>(values[3] & 0xff) << 24u);
}

std::uint32_t packUInt8x4(HelperUInt4 values)
{
    return (values[0] & 0xffu) | ((values[1] & 0xffu) << 8u)
           | ((values[2] & 0xffu) << 16u) | ((values[3] & 0xffu) << 24u);
}

float quantizeToF16(float value)
{
    return widenHalf(narrowToHalf(value));
}

std::uint32_t packUnorm8x4(HelperFloat4 values)
{
    return helperUnorm(values[0], 255.0f) | (helperUnorm(values[1], 255.0f) << 8u)
           | (helperUnorm(values[2], 255.0f) << 16u)
           | (helperUnorm(values[3], 255.0f) << 24u);
}

std::uint32_t packSnorm8x4(HelperFloat4 values)
{
    return helperSnorm(values[0], 127.0f, 0xffu)
           | (helperSnorm(values[1], 127.0f, 0xffu) << 8u)
           | (helperSnorm(values[2], 127.0f, 0xffu) << 16u)
           | (helperSnorm(values[3], 127.0f, 0xffu) << 24u);
}

std::uint32_t packUnorm16x2(HelperFloat2 values)
{
    return helperUnorm(values[0], 65535.0f)
           | (helperUnorm(values[1], 65535.0f) << 16u);
}

std::uint32_t packSnorm16x2(HelperFloat2 values)
{
    return helperSnorm(values[0], 32767.0f, 0xffffu)
           | (helperSnorm(values[1], 32767.0f, 0xffffu) << 16u);
}

HelperFloat4 unpackUnorm8x4(std::uint32_t bits)
{
    return {static_cast<float>(bits & 0xffu) / 255.0f,
            static_cast<float>((bits >> 8u) & 0xffu) / 255.0f,
            static_cast<float>((bits >> 16u) & 0xffu) / 255.0f,
            static_cast<float>(bits >> 24u) / 255.0f};
}

HelperFloat4 unpackSnorm8x4(std::uint32_t bits)
{
    return {helperSnormValue(helperSignedByte(bits & 0xffu), 127.0f),
            helperSnormValue(helperSignedByte((bits >> 8u) & 0xffu), 127.0f),
            helperSnormValue(helperSignedByte((bits >> 16u) & 0xffu), 127.0f),
            helperSnormValue(helperSignedByte(bits >> 24u), 127.0f)};
}

HelperFloat2 unpackUnorm16x2(std::uint32_t bits)
{
    return {static_cast<float>(bits & 0xffffu) / 65535.0f,
            static_cast<float>(bits >> 16u) / 65535.0f};
}

HelperFloat2 unpackSnorm16x2(std::uint32_t bits)
{
    return {helperSnormValue(helperSignedHalfWord(bits & 0xffffu), 32767.0f),
            helperSnormValue(helperSignedHalfWord(bits >> 16u), 32767.0f)};
}

std::uint32_t countOneBits(std::uint32_t value)
{
    return static_cast<std::uint32_t>(std::popcount(value));
}

std::uint32_t reverseBits(std::uint32_t value)
{
    value = ((value >> 1u) & 0x55555555u) | ((value & 0x55555555u) << 1u);
    value = ((value >> 2u) & 0x33333333u) | ((value & 0x33333333u) << 2u);
    value = ((value >> 4u) & 0x0f0f0f0fu) | ((value & 0x0f0f0f0fu) << 4u);
    value = ((value >> 8u) & 0x00ff00ffu) | ((value & 0x00ff00ffu) << 8u);
    return (value >> 16u) | (value << 16u);
}

std::uint32_t countLeadingZeros(std::uint32_t value)
{
    return static_cast<std::uint32_t>(std::countl_zero(value));
}

std::uint32_t countTrailingZeros(std::uint32_t value)
{
    return static_cast<std::uint32_t>(std::countr_zero(value));
}

std::uint32_t firstLeadingBit(std::uint32_t value)
{
    return value == 0u ? 0xffffffffu : 31u - countLeadingZeros(value);
}

std::int32_t firstLeadingBit(std::int32_t value)
{
    auto magnitude = std::bit_cast<std::uint32_t>(value < 0 ? ~value : value);
    return std::bit_cast<std::int32_t>(firstLeadingBit(magnitude));
}

std::uint32_t firstTrailingBit(std::uint32_t value)
{
    return value == 0u ? 0xffffffffu : countTrailingZeros(value);
}

std::uint32_t
    extractBits(std::uint32_t value, std::uint32_t offset, std::uint32_t count)
{
    auto field = helperClampedField(offset, count);

    if (field.count == 0u)
        return 0u;

    return (value >> field.offset) & (0xffffffffu >> (32u - field.count));
}

std::int32_t
    extractBits(std::int32_t value, std::uint32_t offset, std::uint32_t count)
{
    auto field = helperClampedField(offset, count);

    if (field.count == 0u)
        return 0;

    auto raised = std::bit_cast<std::uint32_t>(value)
                  << (32u - field.offset - field.count);
    return std::bit_cast<std::int32_t>(raised) >> (32u - field.count);
}

std::uint32_t insertBits(std::uint32_t value,
                         std::uint32_t newBits,
                         std::uint32_t offset,
                         std::uint32_t count)
{
    auto field = helperClampedField(offset, count);

    if (field.count == 0u)
        return value;

    auto mask = (0xffffffffu >> (32u - field.count)) << field.offset;
    return (value & ~mask) | ((newBits << field.offset) & mask);
}
} // namespace eacp::GPU::CpuCompute
