#include "ImagePatterns.h"
#include "TaggedPng.h"

#include <algorithm>

using namespace nano;

namespace ImageRawDataTests
{
using eacp::Graphics::Image;
using eacp::Graphics::ImageData;
using eacp::Graphics::ImageDecodeOptions;
using TaggedPng::Bytes;

constexpr auto rawData = ImageDecodeOptions {.rawData = true};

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
using TaggedPng::makeColourTaggedPng;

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
