#include "Common.h"

#include <eacp/TestSupport/Nv12.h>

using namespace nano;
using namespace eacp;
using namespace eacp::Testing;

namespace FrameToImageTests
{
constexpr auto evenWidth = 38;
constexpr auto evenHeight = 4;
constexpr auto oddWidth = 37;
constexpr auto oddHeight = 5;

Cameras::CameraFrame nv12Frame(const Vector<std::uint8_t>& pixels,
                               int width,
                               int height,
                               int bytesPerRow,
                               Cameras::YuvMatrix matrix,
                               bool fullRange)
{
    return {width,
            height,
            Cameras::PixelFormat::NV12,
            bytesPerRow,
            0.0,
            pixels.data(),
            nullptr,
            0,
            matrix,
            fullRange};
}

bool convertsTo(const Nv12Color& color, int bytesPerRow)
{
    auto pixels = solidNv12(evenWidth, evenHeight, bytesPerRow, color.sample);
    auto matrix =
        color.bt709 ? Cameras::YuvMatrix::BT709 : Cameras::YuvMatrix::BT601;
    auto frame = nv12Frame(
        pixels, evenWidth, evenHeight, bytesPerRow, matrix, color.fullRange);

    return isSolidRgb8(frame.toImage(), evenWidth, evenHeight, color.expected);
}

auto tKnownColors = test("CameraFrame/nv12KnownColors") = []
{
    for (const auto& color: knownNv12Colors)
        check(convertsTo(color, evenWidth));
};

auto tPaddedStride = test("CameraFrame/nv12SkipsRowPadding") = []
{
    for (const auto& color: knownNv12Colors)
        check(convertsTo(color, evenWidth + 26));
};

auto tOddSize = test("CameraFrame/nv12OddSizeReusesLastChroma") = []
{
    auto pixels = solidNv12(oddWidth, oddHeight, oddWidth, {76, 128, 128});
    auto* lastPair =
        chromaPair(pixels, oddHeight, oddWidth, oddWidth / 2 - 1, oddHeight / 2 - 1);
    lastPair[0] = 85;
    lastPair[1] = 255;

    auto image =
        nv12Frame(
            pixels, oddWidth, oddHeight, oddWidth, Cameras::YuvMatrix::BT601, true)
            .toImage();

    check(image.width() == oddWidth && image.height() == oddHeight);

    for (auto y = 0; y < image.height(); ++y)
    {
        for (auto x = 0; x < image.width(); ++x)
        {
            auto usesLastPair = x >= oddWidth - 3 && y >= oddHeight - 3;
            auto expected = usesLastPair ? Rgb8 {254, 0, 0} : Rgb8 {76, 76, 76};
            check(isNearRgb8(image.at(x, y), expected.r, expected.g, expected.b, 1));
        }
    }
};

auto tTooSmall = test("CameraFrame/nv12BelowOnePairIsEmpty") = []
{
    auto pixels = solidNv12(2, 2, 2, {});
    auto matrix = Cameras::YuvMatrix::BT601;

    check(!nv12Frame(pixels, 1, 2, 2, matrix, true).toImage().isValid());
    check(!nv12Frame(pixels, 2, 1, 2, matrix, true).toImage().isValid());
};
} // namespace FrameToImageTests
