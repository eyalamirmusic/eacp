#include "Common.h"

#include <eacp/Video/Encoder.h>

using namespace nano;
using namespace eacp;

namespace EncoderPixelTests
{
constexpr auto imageWidth = 262;
constexpr auto compositedWidth = 259;
constexpr auto everyAlpha = 256;
constexpr auto compositedRowBytes = compositedWidth * 4;
constexpr auto paddedStride = compositedRowBytes + 12;
constexpr auto paddingByte = std::uint8_t {0xEE};

Graphics::Image makeImageOfEveryColourAndAlpha()
{
    auto pixels = Graphics::ImageData(imageWidth * everyAlpha * 4);
    auto* rgba = pixels.data();

    for (auto alpha = 0; alpha < everyAlpha; ++alpha)
    {
        for (auto x = 0; x < imageWidth; ++x)
        {
            *rgba++ = (std::uint8_t) x;
            *rgba++ = (std::uint8_t) (x + 85);
            *rgba++ = (std::uint8_t) (x + 170);
            *rgba++ = (std::uint8_t) alpha;
        }
    }

    return {imageWidth, everyAlpha, std::move(pixels)};
}

int overBlack(int colour, int alpha)
{
    return ((colour & 0xFF) * alpha + 127) / 255;
}

auto tCompositeOverBlack =
    test("Encoder/compositeOverBlackIsExactAndKeepsRowPadding") = []
{
    auto image = makeImageOfEveryColourAndAlpha();
    auto output = Vector<std::uint8_t> {};
    output.resize(paddedStride * everyAlpha, paddingByte);

    Video::compositeOverBlackBGRA(
        image, output.data(), compositedWidth, everyAlpha, paddedStride);

    auto wrongPixels = 0;
    auto wrongPadding = 0;

    for (auto alpha = 0; alpha < everyAlpha; ++alpha)
    {
        const auto* row = output.data() + alpha * paddedStride;

        for (auto x = 0; x < compositedWidth; ++x)
        {
            const auto* bgra = row + x * 4;

            if (bgra[0] != overBlack(x + 170, alpha)
                || bgra[1] != overBlack(x + 85, alpha)
                || bgra[2] != overBlack(x, alpha) || bgra[3] != 255)
                ++wrongPixels;
        }

        for (auto byte = compositedRowBytes; byte < paddedStride; ++byte)
            if (row[byte] != paddingByte)
                ++wrongPadding;
    }

    check(wrongPixels == 0);
    check(wrongPadding == 0);
};
} // namespace EncoderPixelTests
