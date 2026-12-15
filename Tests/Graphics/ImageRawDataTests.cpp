#include "ImagePatterns.h"

#include <algorithm>
#include <vector>

using namespace nano;

namespace ImageRawDataTests
{
using eacp::Graphics::Image;
using eacp::Graphics::ImageData;
using eacp::Graphics::ImageDecodeOptions;
using Bytes = std::vector<std::uint8_t>;

constexpr auto rawData = ImageDecodeOptions {.rawData = true};

std::uint32_t crc32(const std::uint8_t* data, std::size_t size)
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

std::uint32_t adler32(const Bytes& bytes)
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

void appendBigEndian(Bytes& out, std::uint32_t value)
{
    for (auto shift = 24; shift >= 0; shift -= 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}

void appendChunk(Bytes& png, const char* type, const Bytes& data)
{
    appendBigEndian(png, static_cast<std::uint32_t>(data.size()));
    auto start = png.size();
    png.insert(png.end(), type, type + 4);
    png.insert(png.end(), data.begin(), data.end());
    appendBigEndian(png, crc32(png.data() + start, png.size() - start));
}

Bytes zlibStored(const Bytes& raw)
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

Bytes unfilteredScanlines(const Bytes& pixels, int height)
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
Bytes makeColourTaggedPng(int width,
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

Image decodeRaw(const Bytes& bytes, std::string* error = nullptr)
{
    return Image::decode(
        bytes.data(), static_cast<int>(bytes.size()), rawData, error);
}

Image imageFrom(int width, int height, const Bytes& rgba)
{
    auto pixels = ImageData(static_cast<int>(rgba.size()));
    std::copy(rgba.begin(), rgba.end(), pixels.data());
    return Image(width, height, std::move(pixels));
}
} // namespace ImageRawDataTests

using ImagePatterns::imageFromBytes;
using ImageRawDataTests::decodeRaw;
using ImageRawDataTests::makeColourTaggedPng;

auto tRawRgbaExact = test("Image/rawDataDecodeKeepsTheStoredRgbaBytes") = []
{
    // Partial and zero alpha, with colour under alpha 0, which a premultiplied
    // round trip would lose.
    auto pixels = ImageRawDataTests::Bytes {
        200, 100, 50, 0,   1,   2,   3,   1,   128, 255, 0,  128, 255, 0,  255, 255,
        0,   0,   0,  255, 254, 253, 252, 254, 7,   180, 90, 37,  64,  64, 64,  64};

    auto error = std::string {};
    auto decoded = decodeRaw(makeColourTaggedPng(4, 2, 8, 6, pixels), &error);
    check(error.empty());
    check(decoded == ImageRawDataTests::imageFrom(4, 2, pixels));
};

auto tRawGreyAlphaExact = test("Image/rawDataDecodeExpandsGreyAlphaExactly") = []
{
    auto pixels = ImageRawDataTests::Bytes {10, 0, 128, 77, 255, 1};

    auto decoded = decodeRaw(makeColourTaggedPng(3, 1, 8, 4, pixels));
    check(decoded
          == imageFromBytes(
              3, 1, {10, 10, 10, 0, 128, 128, 128, 77, 255, 255, 255, 1}));
};

auto tRaw16BitHighByte = test("Image/rawDataDecodeKeepsTheHighByteOf16BitPng") = []
{
    auto pixels =
        ImageRawDataTests::Bytes {0x12, 0xAB, 0x80, 0xFF, 0x00, 0x01, 0x7F, 0x80};

    auto decoded = decodeRaw(makeColourTaggedPng(1, 1, 16, 6, pixels));
    check(decoded == imageFromBytes(1, 1, {0x12, 0x80, 0x00, 0x7F}));
};

auto tRawJpegDecodes = test("Image/rawDataDecodesJpeg") = []
{
    auto jpeg = ImagePatterns::makeOpaquePattern(16, 9).toJpeg(0.9f);

    auto decoded =
        decodeRaw(ImageRawDataTests::Bytes(jpeg.data(), jpeg.data() + jpeg.size()));
    check(decoded.width() == 16 && decoded.height() == 9);
    check(decoded.at(0, 0).a == 1.f);
};

auto tRawRejectsGarbage = test("Image/rawDataDecodeReportsMalformedInput") = []
{
    auto error = std::string {};
    auto decoded = decodeRaw({1, 2, 3, 4, 5, 6, 7, 8}, &error);
    check(!decoded);
    check(!error.empty());
};
