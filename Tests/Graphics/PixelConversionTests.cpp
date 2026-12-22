#include "Common.h"
#include "ImagePatterns.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>

namespace PixelConversionTests
{
using namespace nano;
using namespace eacp::Graphics;

// The copies the helpers replaced, kept as they were so each behaviour change
// is stated against the code it came from.
namespace Before
{
// View-Windows.cpp's readbackComposite, which had no clamp (B5).
std::uint8_t viewWindowsStraight(std::uint8_t c, std::uint8_t a)
{
    return static_cast<std::uint8_t>((c * 255 + a / 2) / a);
}

// GlyphRasterizer-Apple.mm and -Linux.cpp: truncating, clamped.
std::uint8_t glyphStraight(int c, int a)
{
    return static_cast<std::uint8_t>(std::min(c * 255 / a, 255));
}

// GlyphRasterizer-Windows.cpp's toByte.
std::uint8_t windowsGlyphToByte(float value)
{
    return static_cast<std::uint8_t>(std::clamp(value * 255.f + 0.5f, 0.f, 255.f));
}
} // namespace Before

Image fromBgra(std::initializer_list<std::uint8_t> bgra, int width)
{
    auto source = ImagePatterns::imageFromBytes(width, 1, bgra);
    return imageFromPremultipliedBgra(
        source.pixels().data(), width, 1, static_cast<std::size_t>(width) * 4);
}

bool pixelIs(const Image& image, int index, std::array<int, 4> rgba)
{
    const auto* p = image.pixels().data() + index * 4;
    return p[0] == rgba[0] && p[1] == rgba[1] && p[2] == rgba[2] && p[3] == rgba[3];
}

auto tOpaqueUnchanged = test("PixelConversion/opaquePixelsAreUnchanged") = []
{
    for (auto c = 0; c < 256; ++c)
        check(unpremultiplyChannel(c, 255) == c);

    auto image = fromBgra({10, 20, 30, 255, 0, 128, 255, 255}, 2);
    check(pixelIs(image, 0, {30, 20, 10, 255}));
    check(pixelIs(image, 1, {255, 128, 0, 255}));
};

auto tAlphaZeroIsZero = test("PixelConversion/alphaZeroGivesAllZeros") = []
{
    check(unpremultiplyChannel(0, 0) == 0);
    check(unpremultiplyChannel(200, 0) == 0);

    auto image = fromBgra({0, 0, 0, 0, 50, 60, 70, 0}, 2);
    check(pixelIs(image, 0, {0, 0, 0, 0}));
    check(pixelIs(image, 1, {0, 0, 0, 0}));

    std::uint8_t rgba[] = {50, 60, 70, 0};
    unpremultiplyRgba8(rgba, 1);
    check(rgba[0] == 0 && rgba[1] == 0 && rgba[2] == 0 && rgba[3] == 0);
};

auto tMidAlphaRoundTrip = test("PixelConversion/midAlphaRoundTrips") = []
{
    // Premultiplied as View-Windows' drawImageIntoContext does it, then back:
    // at alpha 128 every straight value survives to within the one-in-128
    // step the premultiplied byte can hold.
    const auto alpha = 128;

    for (auto straight = 0; straight < 256; ++straight)
    {
        auto premultiplied = (straight * alpha + 127) / 255;
        auto back = unpremultiplyChannel(premultiplied, alpha);
        check(std::abs(back - straight) <= 1);
    }

    check(unpremultiplyChannel(64, 128) == 128);
    check(unpremultiplyChannel(100, 200) == 128);
};

auto tInvalidSaturates = test("PixelConversion/colourAboveAlphaSaturatesTo255") = []
{
    check(unpremultiplyChannel(200, 100) == 255);
    check(unpremultiplyChannel(255, 1) == 255);

    auto image = fromBgra({255, 150, 101, 100}, 1);
    check(pixelIs(image, 0, {255, 255, 255, 100}));

    std::uint8_t rgba[] = {101, 150, 255, 100};
    unpremultiplyRgba8(rgba, 1);
    check(rgba[0] == 255 && rgba[1] == 255 && rgba[2] == 255 && rgba[3] == 100);
};

auto tViewWindowsWrapped =
    test("PixelConversion/viewWindowsCopyWrappedWhereTheHelperSaturates") = []
{
    // B5, shown only by this characterisation: no public path draws an
    // invalid premultiplied pixel into the snapshot target.
    check(Before::viewWindowsStraight(200, 100) == 254);
    check(Before::viewWindowsStraight(255, 1) == 255 * 255 % 256);
    check(unpremultiplyChannel(200, 100) == 255);
    check(unpremultiplyChannel(255, 1) == 255);

    for (auto a = 1; a < 256; ++a)
        for (auto c = 0; c <= a; ++c)
            check(Before::viewWindowsStraight((std::uint8_t) c, (std::uint8_t) a)
                  == unpremultiplyChannel(c, a));
};

auto tGlyphsRoundNow = test("PixelConversion/glyphCopiesTruncatedAndNowRound") = []
{
    // The Apple and Linux colour-glyph paths truncated: a straight value
    // half a step or more above a whole number now rounds up by one.
    check(Before::glyphStraight(100, 200) == 127);
    check(unpremultiplyChannel(100, 200) == 128);

    check(Before::glyphStraight(1, 3) == 85);
    check(unpremultiplyChannel(1, 3) == 85);

    auto raised = 0;

    for (auto a = 1; a < 256; ++a)
        for (auto c = 0; c <= a; ++c)
        {
            auto change = unpremultiplyChannel(c, a) - Before::glyphStraight(c, a);
            check(change == 0 || change == 1);
            raised += change;
        }

    check(raised > 0);
};

auto tBgraOrder = test("PixelConversion/bgraBecomesRgba") = []
{
    auto image = fromBgra({1, 2, 3, 255, 40, 80, 120, 160}, 2);

    check(image.width() == 2 && image.height() == 1);
    check(pixelIs(image, 0, {3, 2, 1, 255}));
    check(pixelIs(image, 1, {191, 128, 64, 160}));
};

auto tEveryPairMatchesTheChannelHelper =
    test("PixelConversion/everyChannelAndAlphaMatchesTheChannelHelper") = []
{
    auto bgra = ImageData {};

    for (auto alpha = 0; alpha < 256; ++alpha)
        for (auto channel = 0; channel < 256; ++channel)
            for (auto byte: {channel, 255 - channel, channel / 2, alpha})
                bgra.add(static_cast<std::uint8_t>(byte));

    auto image = imageFromPremultipliedBgra(bgra.data(), 256, 256, 256 * 4);
    check(image.isValid());

    auto matches = true;

    for (auto i = 0; i < 256 * 256; ++i)
    {
        const auto* source = bgra.data() + i * 4;
        auto alpha = source[3];

        matches = matches
                  && pixelIs(image,
                             i,
                             {unpremultiplyChannel(source[2], alpha),
                              unpremultiplyChannel(source[1], alpha),
                              unpremultiplyChannel(source[0], alpha),
                              alpha});
    }

    check(matches);
};

auto tStrideSkipsPadding = test("PixelConversion/strideSkipsRowPadding") = []
{
    // Two 1-pixel rows 8 bytes apart, the padding filled with junk.
    const std::uint8_t bgra[] = {1, 2, 3, 255, 9, 9, 9, 9, 4, 5, 6, 255, 9, 9, 9, 9};
    auto image = imageFromPremultipliedBgra(bgra, 1, 2, 8);

    check(image.width() == 1 && image.height() == 2);
    check(pixelIs(image, 0, {3, 2, 1, 255}));
    check(pixelIs(image, 1, {6, 5, 4, 255}));
};

auto tBgraRefusals = test("PixelConversion/invalidSourcesGiveAnEmptyImage") = []
{
    const std::uint8_t bgra[] = {1, 2, 3, 255, 4, 5, 6, 255};

    check(!imageFromPremultipliedBgra(nullptr, 1, 1, 4));
    check(!imageFromPremultipliedBgra(bgra, 0, 1, 4));
    check(!imageFromPremultipliedBgra(bgra, 1, -1, 4));
    check(!imageFromPremultipliedBgra(bgra, 2, 1, 7));
};

auto tValidImageSize = test("PixelConversion/isValidImageSizeEdges") = []
{
    constexpr auto intMax = std::numeric_limits<int>::max();
    constexpr auto maxPixels = intMax / 4;

    check(isValidImageSize(1, 1));
    check(!isValidImageSize(0, 1));
    check(!isValidImageSize(1, 0));
    check(!isValidImageSize(0, 0));
    check(!isValidImageSize(-1, 4));
    check(!isValidImageSize(4, -1));
    check(!isValidImageSize(std::numeric_limits<int>::min(), 1));

    check(isValidImageSize(maxPixels, 1));
    check(isValidImageSize(1, maxPixels));
    check(!isValidImageSize(maxPixels + 1, 1));
    check(!isValidImageSize(1, maxPixels + 1));
    check(!isValidImageSize(65536, 65536));
    check(isValidImageSize(16384, 32767));
    check(!isValidImageSize(16384, 32768));
    check(!isValidImageSize(intMax, intMax));
};

auto tUnitToByte = test("PixelConversion/unitToByteRoundsAndClamps") = []
{
    check(unitToByte(0.f) == 0);
    check(unitToByte(1.f) == 255);
    check(unitToByte(0.5f) == 128);
    check(unitToByte(-0.25f) == 0);
    check(unitToByte(1.5f) == 255);
    check(unitToByte(std::numeric_limits<float>::infinity()) == 255);
    check(unitToByte(-std::numeric_limits<float>::infinity()) == 0);
    check(unitToByte(std::numeric_limits<float>::quiet_NaN()) == 0);

    check(unitToByte(1.4f / 255.f) == 1);
    check(unitToByte(1.6f / 255.f) == 2);
    check(unitToByte(0.4f / 255.f) == 0);

    for (auto byte = 0; byte < 256; ++byte)
        check(unitToByte(byte / 255.f) == byte);

    // Image.cpp's and GradientRamps.cpp's toByte: lround of the clamped
    // product, which this matches exactly on every float in range.
    for (auto step = 0; step <= 100000; ++step)
    {
        auto value = step / 100000.f;
        check(unitToByte(value) == std::lround(value * 255.f));
    }
};

auto tByteToUnit = test("PixelConversion/byteToUnitInvertsUnitToByte") = []
{
    check(byteToUnit(0) == 0.f);
    check(byteToUnit(255) == 1.f);

    for (auto byte = 0; byte < 256; ++byte)
        check(unitToByte(byteToUnit((std::uint8_t) byte)) == byte);
};

auto tWindowsToByteDiffers =
    test("PixelConversion/windowsGlyphToByteDifferedOnlyByDoubleRounding") = []
{
    // value * 255 + 0.5 is rounded once more in float, so a product a hair
    // under a half could round up there; that and NaN (undefined there, 0
    // now) are the only differences, and never more than one step.
    for (auto step = 0; step <= 1000000; ++step)
    {
        auto value = step / 1000000.f;
        auto change = Before::windowsGlyphToByte(value) - unitToByte(value);
        check(change == 0 || change == 1);
    }

    check(Before::windowsGlyphToByte(-1.f) == unitToByte(-1.f));
    check(Before::windowsGlyphToByte(2.f) == unitToByte(2.f));
};
} // namespace PixelConversionTests
