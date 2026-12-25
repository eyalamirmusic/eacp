#include "Common.h"

#include <eacp/TestSupport/Nv12.h>

using namespace nano;
using namespace eacp;
using namespace VideoTests;

namespace FrameImageTests
{
constexpr auto frameWidth = 19;
constexpr auto frameHeight = 3;
constexpr auto tightStride = frameWidth * 4;
constexpr auto paddedStride = tightStride + 12;

std::uint8_t channelValue(int x, int y, int channel)
{
    return (std::uint8_t) (x * 11 + y * 61 + channel * 29);
}

Video::VideoFrame makeBgraFrame(int rowBytes, int reportedStride)
{
    constexpr auto paddingByte = std::uint8_t {0xEE};

    auto pixels = Vector<std::uint8_t> {};
    pixels.resize(rowBytes * frameHeight, paddingByte);

    for (auto y = 0; y < frameHeight; ++y)
    {
        for (auto x = 0; x < frameWidth; ++x)
        {
            auto* bgra = pixels.data() + y * rowBytes + x * 4;
            bgra[0] = channelValue(x, y, 2);
            bgra[1] = channelValue(x, y, 1);
            bgra[2] = channelValue(x, y, 0);
            bgra[3] = channelValue(x, y, 3);
        }
    }

    auto info = Video::FrameInfo {};
    info.width = frameWidth;
    info.height = frameHeight;
    info.bytesPerRow = reportedStride;

    return Video::VideoFrame::fromPixels(std::move(pixels), info);
}

bool hasExpectedRgba(const Graphics::Image& image)
{
    if (image.width() != frameWidth || image.height() != frameHeight)
        return false;

    const auto* rgba = image.pixels().data();

    for (auto y = 0; y < frameHeight; ++y)
        for (auto x = 0; x < frameWidth; ++x)
            for (auto channel = 0; channel < 4; ++channel)
                if (*rgba++ != channelValue(x, y, channel))
                    return false;

    return true;
}

auto tPaddedBgra = test("FrameImage/paddedBgraKeepsEveryChannel") = []
{
    auto frame = makeBgraFrame(paddedStride, paddedStride);
    check(hasExpectedRgba(Video::toImage(frame)));
};

auto tZeroStride = test("FrameImage/zeroStrideMeansTightRows") = []
{
    auto frame = makeBgraFrame(tightStride, 0);
    check(hasExpectedRgba(Video::toImage(frame)));
};

auto tInvalidFrame = test("FrameImage/invalidFrameGivesEmptyImage") = []
{
    check(!Video::toImage(Video::VideoFrame {}).isValid());
    check(!Video::imageFromBgra(nullptr, 4, 4, 16).isValid());
};

constexpr auto evenWidth = 38;
constexpr auto evenHeight = 4;
constexpr auto oddWidth = 37;
constexpr auto oddHeight = 5;

Video::VideoFrame nv12Frame(Vector<std::uint8_t> pixels,
                            int width,
                            int height,
                            int bytesPerRow,
                            Video::YuvMatrix matrix,
                            bool fullRange)
{
    auto info = Video::FrameInfo {};
    info.width = width;
    info.height = height;
    info.bytesPerRow = bytesPerRow;
    info.format = Video::FramePixelFormat::NV12;
    info.yuvMatrix = matrix;
    info.fullRangeYuv = fullRange;

    return Video::VideoFrame::fromPixels(std::move(pixels), info);
}

bool convertsTo(const Nv12Color& color, int bytesPerRow)
{
    auto matrix = color.bt709 ? Video::YuvMatrix::BT709 : Video::YuvMatrix::BT601;
    auto frame =
        nv12Frame(solidNv12(evenWidth, evenHeight, bytesPerRow, color.sample),
                  evenWidth,
                  evenHeight,
                  bytesPerRow,
                  matrix,
                  color.fullRange);

    return isSolidRgb8(Video::toImage(frame), evenWidth, evenHeight, color.expected);
}

auto tNv12KnownColors = test("FrameImage/nv12KnownColors") = []
{
    for (const auto& color: knownNv12Colors)
        check(convertsTo(color, evenWidth));
};

auto tNv12PaddedStride = test("FrameImage/nv12SkipsRowPadding") = []
{
    for (const auto& color: knownNv12Colors)
        check(convertsTo(color, evenWidth + 26));
};

auto tNv12OddSize = test("FrameImage/nv12OddSizeReusesLastChroma") = []
{
    auto pixels = solidNv12(oddWidth, oddHeight, oddWidth, {76, 128, 128});
    auto* lastPair =
        chromaPair(pixels, oddHeight, oddWidth, oddWidth / 2 - 1, oddHeight / 2 - 1);
    lastPair[0] = 85;
    lastPair[1] = 255;

    auto image = Video::toImage(nv12Frame(std::move(pixels),
                                          oddWidth,
                                          oddHeight,
                                          oddWidth,
                                          Video::YuvMatrix::BT601,
                                          true));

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

auto tNv12TooSmall = test("FrameImage/nv12BelowOnePairIsEmpty") = []
{
    auto matrix = Video::YuvMatrix::BT601;
    auto narrow = nv12Frame(solidNv12(2, 2, 2, {}), 1, 2, 2, matrix, true);
    auto flat = nv12Frame(solidNv12(2, 2, 2, {}), 2, 1, 2, matrix, true);

    check(!Video::toImage(narrow).isValid());
    check(!Video::toImage(flat).isValid());
};
} // namespace FrameImageTests
