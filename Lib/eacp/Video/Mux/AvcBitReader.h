#pragma once

#include <eacp/Core/Utils/Common.h>

#include <cstdint>
#include <optional>

namespace eacp::Video::Mp4
{
// Emulation prevention bytes are read like any other.
class AvcBitReader
{
public:
    explicit AvcBitReader(Span<const std::uint8_t> bytesToRead)
        : bytes(bytesToRead)
    {
    }

    std::optional<std::uint32_t> readBit()
    {
        if (byteIndex >= bytes.size())
            return {};

        auto bit = bytes[byteIndex] >> (7 - bitIndex) & 1u;

        if (++bitIndex == 8)
        {
            bitIndex = 0;
            ++byteIndex;
        }

        return bit;
    }

    // At most 32.
    std::optional<std::uint32_t> readBits(int count)
    {
        auto value = 0u;

        for (auto i = 0; i < count; ++i)
        {
            auto bit = readBit();

            if (!bit)
                return {};

            value = value << 1 | *bit;
        }

        return value;
    }

    std::optional<std::uint32_t> readExpGolomb()
    {
        constexpr auto maxLeadingZeros = 31;
        auto leadingZeros = 0;

        while (true)
        {
            auto bit = readBit();

            if (!bit)
                return {};

            if (*bit == 1)
                break;

            if (++leadingZeros > maxLeadingZeros)
                return {};
        }

        auto suffix = readBits(leadingZeros);

        if (!suffix)
            return {};

        return (1u << leadingZeros) - 1 + *suffix;
    }

private:
    Span<const std::uint8_t> bytes;
    int byteIndex = 0;
    int bitIndex = 0;
};
} // namespace eacp::Video::Mp4
