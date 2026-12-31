#pragma once

#include <eacp/Core/Utils/Common.h>

#include <cstdint>

namespace eacp::Video::Mp4
{
// Big-endian ISOBMFF fields, appended to memory.
class BoxWriter
{
public:
    void writeU8(std::uint8_t value) { bytes.push_back(value); }
    void writeU16(std::uint16_t value) { writeBigEndian(value, 2); }
    void writeU24(std::uint32_t value) { writeBigEndian(value, 3); }
    void writeU32(std::uint32_t value) { writeBigEndian(value, 4); }
    void writeU64(std::uint64_t value) { writeBigEndian(value, 8); }

    void writeU32Or64(std::uint64_t value, bool is64Bit)
    {
        writeBigEndian(value, is64Bit ? 8 : 4);
    }

    void writeZeros(int count) { bytes.resize(bytes.size() + count); }
    void writeBytes(Span<const std::uint8_t> data) { bytes.addFrom(data); }

    template <typename WriteBody>
    void writeBox(std::uint32_t type, WriteBody&& writeBody)
    {
        auto start = bytes.size();
        writeU32(0);
        writeU32(type);
        writeBody();

        auto size = static_cast<std::uint32_t>(bytes.size() - start);

        for (auto i = 0; i < 4; ++i)
            bytes[start + i] = static_cast<std::uint8_t>(size >> (24 - 8 * i));
    }

    template <typename WriteBody>
    void writeFullBox(std::uint32_t type,
                      int version,
                      std::uint32_t flags,
                      WriteBody&& writeBody)
    {
        writeBox(type,
                 [&]
                 {
                     writeU8(static_cast<std::uint8_t>(version));
                     writeU24(flags);
                     writeBody();
                 });
    }

    const Vector<std::uint8_t>& data() const { return bytes; }

private:
    void writeBigEndian(std::uint64_t value, int count)
    {
        for (auto shift = 8 * (count - 1); shift >= 0; shift -= 8)
            bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    }

    Vector<std::uint8_t> bytes;
};
} // namespace eacp::Video::Mp4
