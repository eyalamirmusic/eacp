#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace TaggedPng
{
using Bytes = std::vector<std::uint8_t>;

inline std::uint32_t crc32(const std::uint8_t* data, std::size_t size)
{
    auto crc = 0xFFFFFFFFu;
    for (auto i = std::size_t {0}; i < size; ++i)
    {
        crc ^= data[i];
        for (auto bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

inline std::uint32_t adler32(const Bytes& bytes)
{
    auto a = 1u;
    auto b = 0u;
    for (auto byte: bytes)
    {
        a = (a + byte) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

inline void appendBigEndian(Bytes& out, std::uint32_t value)
{
    for (auto shift = 24; shift >= 0; shift -= 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}

inline void appendChunk(Bytes& png, const char* type, const Bytes& data)
{
    appendBigEndian(png, static_cast<std::uint32_t>(data.size()));
    auto start = png.size();
    png.insert(png.end(), type, type + 4);
    png.insert(png.end(), data.begin(), data.end());
    appendBigEndian(png, crc32(png.data() + start, png.size() - start));
}

// One stored block: at most 65535 bytes.
inline Bytes zlibStored(const Bytes& raw)
{
    auto length = static_cast<std::uint16_t>(raw.size());
    auto inverted = static_cast<std::uint16_t>(~length);
    auto out = Bytes {0x78, 0x01, 0x01};
    out.push_back(static_cast<std::uint8_t>(length & 0xFF));
    out.push_back(static_cast<std::uint8_t>(length >> 8));
    out.push_back(static_cast<std::uint8_t>(inverted & 0xFF));
    out.push_back(static_cast<std::uint8_t>(inverted >> 8));
    out.insert(out.end(), raw.begin(), raw.end());
    appendBigEndian(out, adler32(raw));
    return out;
}

inline Bytes unfilteredScanlines(const Bytes& pixels, int height)
{
    auto rowBytes = pixels.size() / static_cast<std::size_t>(height);
    auto out = Bytes {};
    for (auto row = std::size_t {0}; row < static_cast<std::size_t>(height); ++row)
    {
        out.push_back(0);
        auto first = pixels.begin() + static_cast<std::ptrdiff_t>(row * rowBytes);
        out.insert(out.end(), first, first + static_cast<std::ptrdiff_t>(rowBytes));
    }
    return out;
}

// A PNG declaring linear gamma and wide-gamut primaries, which a colour-managed
// decoder converts; a raw-data decode must ignore both.
inline Bytes makeColourTaggedPng(int width,
                                 int height,
                                 std::uint8_t bitDepth,
                                 std::uint8_t colourType,
                                 const Bytes& pixels)
{
    auto png = Bytes {137, 80, 78, 71, 13, 10, 26, 10};

    auto header = Bytes {};
    appendBigEndian(header, static_cast<std::uint32_t>(width));
    appendBigEndian(header, static_cast<std::uint32_t>(height));
    header.insert(header.end(), {bitDepth, colourType, 0, 0, 0});
    appendChunk(png, "IHDR", header);

    auto gamma = Bytes {};
    appendBigEndian(gamma, 100000);
    appendChunk(png, "gAMA", gamma);

    auto chromaticities = Bytes {};
    for (auto value: {31270u, 32900u, 64000u, 33000u, 21000u, 71000u, 15000u, 6000u})
        appendBigEndian(chromaticities, value);
    appendChunk(png, "cHRM", chromaticities);

    appendChunk(png, "IDAT", zlibStored(unfilteredScanlines(pixels, height)));
    appendChunk(png, "IEND", {});
    return png;
}
} // namespace TaggedPng
