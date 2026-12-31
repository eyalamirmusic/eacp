#include "Common.h"

#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/TestSupport/LogCapture.h>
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

auto tPremultiplyKeepsAlpha =
    test("Encoder/premultiplyToBGRAIsExactAndKeepsAlphaAndRowPadding") = []
{
    auto image = makeImageOfEveryColourAndAlpha();
    auto output = Vector<std::uint8_t> {};
    output.resize(paddedStride * everyAlpha, paddingByte);

    Video::premultiplyToBGRA(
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
                || bgra[2] != overBlack(x, alpha) || bgra[3] != alpha)
                ++wrongPixels;
        }

        for (auto byte = compositedRowBytes; byte < paddedStride; ++byte)
            if (row[byte] != paddingByte)
                ++wrongPadding;
    }

    check(wrongPixels == 0);
    check(wrongPadding == 0);
};

Video::EncoderSpec alphaMovieSpec()
{
    auto spec = Video::EncoderSpec {};
    spec.video.width = 192;
    spec.video.height = 96;
    spec.video.bitrate = 1'000'000;
    spec.video.codec = Video::VideoCodec::HevcWithAlpha;
    return spec;
}

void checkRefusedWithoutTouching(std::string_view extension, std::string_view reason)
{
    auto file = TemporaryFile {extension};
    constexpr auto contents = std::string_view {"an older movie"};
    Files::writeFile(file.path(), contents);

    auto log = LogCapture {};
    auto encoder = Video::makeEncoder();

    check(!encoder->begin(file.path(), alphaMovieSpec()));
    check(log.saw(reason));
    check(Files::readFile(file.path()) == contents);
}

auto tH264IsTheDefault =
    VideoTests::encoderTest("Encoder/writesH264UnlessAskedOtherwise") = []
{
    check(Video::VideoSpec {}.codec == Video::VideoCodec::H264);
    check(Video::canEncode(Video::VideoCodec::H264));
};

auto tRefusesUnsupportedCodec =
    test("Encoder/refusesAlphaWhereTheSystemCannotWriteIt") = []
{
    if (Video::canEncode(Video::VideoCodec::HevcWithAlpha))
        return;

    checkRefusedWithoutTouching(".mov", "cannot write HEVC with alpha");
};

auto tRefusesAlphaInMp4 = test("Encoder/refusesAlphaInAnMp4File") = []
{
    if (!Video::canEncode(Video::VideoCodec::HevcWithAlpha))
        return;

    checkRefusedWithoutTouching(".mp4", "needs a .mov file");
};
} // namespace EncoderPixelTests
