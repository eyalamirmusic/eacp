#include "Common.h"

#include <eacp/TestSupport/LogCapture.h>

#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/Video/Demux/Mp4Demuxer.h>
#include <eacp/Video/Encode/H264Encoder-Linux.h>
#include <eacp/Video/Mux/Mp4Muxer.h>

using namespace nano;

namespace H264EncoderTests
{
using namespace eacp;
using VideoTests::encoderTest;

constexpr auto timescale = 90000u;

// A bar sweeping over a gradient, with noise in one corner.
struct MovingPicture
{
    MovingPicture(int widthToUse, int heightToUse)
        : width(widthToUse)
        , height(heightToUse)
        , bytesPerRow(widthToUse * 4 + 12)
    {
        bytes.resize(bytesPerRow * height);
    }

    const std::uint8_t* draw(int index)
    {
        for (auto y = 0; y < height; ++y)
        {
            for (auto x = 0; x < width; ++x)
            {
                auto* pixel = bytes.data() + y * bytesPerRow + x * 4;
                auto inBar = (x + index * 8) % width < 24;
                auto inNoise = x < width / 4 && y < height / 4;
                noise = noise * 1664525u + 1013904223u;

                pixel[0] = static_cast<std::uint8_t>(inNoise ? noise >> 24 : x);
                pixel[1] = static_cast<std::uint8_t>(inBar ? 240 : y);
                pixel[2] = static_cast<std::uint8_t>(index * 3);
                pixel[3] = 255;
            }
        }

        return bytes.data();
    }

    int width = 0;
    int height = 0;
    int bytesPerRow = 0;
    Vector<std::uint8_t> bytes;
    std::uint32_t noise = 1;
};

void checkBeginFails(const std::string& libraryPath, std::string_view expectedLog)
{
    auto path = ScopedEnv {Video::openH264PathVariable, libraryPath};
    auto log = LogCapture {};
    auto encoder = Video::H264Encoder {};
    auto picture = MovingPicture {64, 64};

    check(!encoder.begin({.width = 64, .height = 64, .bitrate = 500'000}));
    check(!encoder.isRunning());
    check(log.saw(expectedLog));

    encoder.requestKeyframe();
    check(!encoder.encode(picture.draw(0), picture.bytesPerRow, 0.0));
}

auto tMissingLibrary = test("H264Encoder/missingLibraryIsReported") = []
{
    constexpr auto missing = "/nonexistent/libopenh264.so.8";
    checkBeginFails(missing, missing);
    checkBeginFails(missing, Video::openH264PathVariable);
};

auto tWrongLibrary = test("H264Encoder/libraryWithoutOpenH264IsReported") = []
{ checkBeginFails("libm.so.6", "without OpenH264's functions"); };

auto tStubLibrary = test("H264Encoder/stubLibraryIsReported") = []
{ checkBeginFails(EACP_OPENH264_STUB_PATH, "creates no encoder"); };

auto tCompatibleReleases = test("H264Encoder/onlyReleasesWithTheSameAbiAreUsed") = []
{
    check(Video::isCompatibleOpenH264({2, 6, 0}));
    check(Video::isCompatibleOpenH264({2, 7, 0}));
    check(Video::isCompatibleOpenH264({2, 8, 1}));
    check(!Video::isCompatibleOpenH264({2, 5, 1}));
    check(!Video::isCompatibleOpenH264({1, 8, 0}));
    check(!Video::isCompatibleOpenH264({3, 0, 0}));
};

auto tRefusesBadSpecs = test("H264Encoder/refusesSpecsItCannotEncode") = []
{
    auto encoder = Video::H264Encoder {};

    check(!encoder.begin({.width = 0, .height = 0, .bitrate = 500'000}));
    check(!encoder.begin({.width = 15, .height = 64, .bitrate = 500'000}));
    check(!encoder.begin({.width = 64, .height = 64, .bitrate = 0}));
};

auto tEncodeAndDemux =
    encoderTest("H264Encoder/muxedFileKeepsSizeTimesAndKeyframes") = []
{
    constexpr auto fps = 10;
    constexpr auto numPictures = 45;
    constexpr auto requestedKeyframe = 7;

    auto spec = Video::VideoSpec {
        .width = 321, .height = 241, .bitrate = 400'000, .fps = fps};
    auto encoder = Video::H264Encoder {};
    check(encoder.begin(spec));
    check(encoder.width() == 320);
    check(encoder.height() == 240);

    auto file = TemporaryFile {".mp4"};
    auto muxer = Video::Mp4Muxer {};
    check(muxer.open(file.path(),
                     {.video = {.width = encoder.width(),
                                .height = encoder.height(),
                                .timescale = timescale}}));

    auto picture = MovingPicture {spec.width, spec.height};
    auto times = Vector<std::int64_t> {};
    auto seconds = 0.0;

    for (auto index = 0; index < numPictures; ++index)
    {
        if (index == requestedKeyframe)
            encoder.requestKeyframe();

        auto encoded =
            encoder.encode(picture.draw(index), picture.bytesPerRow, seconds);
        check(encoded.has_value());

        if (!encoded)
            return;

        times.push_back(std::llround(seconds * timescale));
        check(muxer.appendVideo(encoded->accessUnit, times.back(), timescale / fps));

        seconds += index % 3 == 0 ? 0.15 : 0.075;
    }

    check(muxer.finish());

    auto demuxer = Video::Mp4Demuxer {};
    check(demuxer.open(file.path()));
    check(demuxer.track().codec == Video::Mp4Codec::H264);
    check(demuxer.track().width == 320);
    check(demuxer.track().height == 240);
    check(demuxer.samples().size() == numPictures);

    if (demuxer.samples().size() != numPictures)
        return;

    auto lastKeyframe = 0;
    auto longestRun = 0;

    for (auto index = 0; index < numPictures; ++index)
    {
        auto& sample = demuxer.samples()[index];
        check(sample.presentationTime == times[index]);

        if (sample.keyframe)
            lastKeyframe = index;

        longestRun = std::max(longestRun, index - lastKeyframe);
    }

    check(demuxer.samples()[0].keyframe);
    check(demuxer.samples()[requestedKeyframe].keyframe);
    check(!demuxer.samples()[1].keyframe);
    check(longestRun < 2 * fps);
};

auto tNoSkipping = encoderTest("H264Encoder/keepsEveryPictureWhenStarvedOfBits") = []
{
    auto encoder = Video::H264Encoder {};
    check(
        encoder.begin({.width = 320, .height = 240, .bitrate = 20'000, .fps = 60}));

    auto picture = MovingPicture {320, 240};
    auto numEncoded = 0;

    for (auto index = 0; index < 150; ++index)
        if (encoder.encode(picture.draw(index), picture.bytesPerRow, index / 60.0))
            ++numEncoded;

    check(numEncoded == 150);
};

auto tRestart = encoderTest("H264Encoder/beginsAgainWithAnotherSize") = []
{
    auto encoder = Video::H264Encoder {};

    for (auto side: {16, 64, 130})
    {
        check(encoder.begin(
            {.width = side, .height = side, .bitrate = 300'000, .fps = 120}));

        auto picture = MovingPicture {side, side};
        auto encoded = encoder.encode(picture.draw(0), picture.bytesPerRow, 0.0);
        check(encoded && encoded->keyframe);
    }
};

auto tWrongPictureSize = encoderTest("H264Encoder/pictureOfAnotherSizeStopsIt") = []
{
    auto log = LogCapture {};
    auto encoder = Video::H264Encoder {};
    check(encoder.begin({.width = 64, .height = 64, .bitrate = 300'000}));

    check(!encoder.encode(Video::I420Frame {32, 32}, 0.0));
    check(!encoder.isRunning());
    check(log.saw("does not fit"));
};
} // namespace H264EncoderTests
