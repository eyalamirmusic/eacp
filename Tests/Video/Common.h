#pragma once

#include <eacp/TestSupport/Pixels.h>

#include <eacp/Core/App/App.h>
#include <eacp/Core/Maths/Maths.h>
#include <eacp/Core/Platform/Platform.h>
#include <eacp/Video/Decode/FrameImage.h>
#include <eacp/Video/Decode/Player.h>
#include <eacp/Video/SyntheticClip.h>
#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <string>
#include <string_view>

using namespace eacp::Testing;

namespace VideoTests
{
using namespace eacp;

// Empty when there is an OpenH264 here that encodes and decodes.
std::string findOpenH264Problem();

// Why this machine has no codec, empty when it has one.
inline const std::string& codecProblem()
{
    if constexpr (Platform::isLinux())
    {
        static const auto problem = findOpenH264Problem();
        return problem;
    }
    else
    {
        static const auto noProblem = std::string {};
        return noProblem;
    }
}

struct SkippedTest
{
    std::string name;
    std::string reason;
};

inline Vector<SkippedTest>& skippedTests()
{
    static auto tests = Vector<SkippedTest> {};
    return tests;
}

struct CodecTest
{
    CodecTest& operator=(const std::function<void()>& body)
    {
        if (skipReason.empty())
            nano::test(name, body);
        else
            skippedTests().push_back({name, skipReason});

        return *this;
    }

    std::string name;
    std::string skipReason;
};

// A test that needs the platform's encoder: not registered, and listed as
// skipped, where there is none.
inline CodecTest encoderTest(std::string_view name)
{
    return {std::string {name}, codecProblem()};
}

// The same for a test that decodes what the encoder wrote.
inline CodecTest codecTest(std::string_view name)
{
    return {std::string {name}, codecProblem()};
}

// A decoder that makes frames up. The entire queueing, playhead and clock layer
// above Decoder is portable C++, so it can be exercised end to end without a
// file, a codec or an OS anywhere in the test.
//
// Each frame carries its own index in pixel byte 0, so a test can assert which
// frame it was handed rather than inferring it from the timestamp.
struct FakeDecoder final : Video::Decoder
{
    FakeDecoder(int frameCountToUse, double frameRateToUse)
        : frameCount(frameCountToUse)
        , frameRate(frameRateToUse)
    {
    }

    bool open(const FilePath&) override { return true; }

    Video::VideoInfo info() const override
    {
        auto videoInfo = Video::VideoInfo {};
        videoInfo.width = width;
        videoInfo.height = height;
        videoInfo.frameRate = frameRate;
        videoInfo.duration = frameCount / frameRate;
        return videoInfo;
    }

    bool nextFrame(Video::VideoFrame& out) override
    {
        if (nextIndex >= frameCount)
            return false;

        auto frameInfo = Video::FrameInfo {};
        frameInfo.width = width;
        frameInfo.height = height;
        frameInfo.bytesPerRow = width * 4;
        frameInfo.seconds = nextIndex / frameRate;
        frameInfo.duration = 1.0 / frameRate;

        auto pixels = Vector<std::uint8_t> {};
        pixels.resize(width * height * 4);
        pixels.data()[0] = (std::uint8_t) nextIndex;

        out = Video::VideoFrame::fromPixels(std::move(pixels), frameInfo);
        ++nextIndex;
        ++framesDecoded;
        return true;
    }

    void seek(double seconds, Video::SeekMode) override
    {
        nextIndex = (int) std::floor(seconds * frameRate);
        nextIndex = std::max(0, std::min(nextIndex, frameCount));
        ++seekCount;
    }

    int width = 2;
    int height = 2;
    int frameCount = 0;
    double frameRate = 10.0;

    int nextIndex = 0;
    std::atomic<int> framesDecoded {0};
    std::atomic<int> seekCount {0};
};

// The index a frame was made with, or -1 for an invalid frame.
inline int indexOf(const Video::VideoFrame& frame)
{
    const auto* pixels = frame.pixels();
    return pixels != nullptr ? (int) pixels[0] : -1;
}

// A stream over `frameCount` synthetic frames at `frameRate`, plus the decoder
// so a test can inspect how much work it was actually asked to do.
struct FakeStream
{
    FakeStream(int frameCount, double frameRate = 10.0, int queueDepth = 4)
    {
        auto owned = makeOwned<FakeDecoder>(frameCount, frameRate);
        decoder = owned.get();

        auto options = Video::StreamOptions {};
        options.queueDepth = queueDepth;
        stream.open(std::move(owned), options);
    }

    FakeDecoder* decoder = nullptr;
    Video::FrameStream stream;
};

constexpr auto waitTimeout = Time::MS {2000};

// Small and short: the round-trip and demuxer tests are about the platform
// decoder agreeing with the platform encoder, not about throughput. 16 frames,
// two full turns of the colour cycle.
inline Video::SyntheticClipOptions smallTestClip()
{
    return {.width = 320, .height = 240, .fps = 10, .duration = 1.6};
}

// Goes through Video::toImage rather than frame.pixels(), because on the
// zero-copy backends a decoded frame carries a platform buffer and no CPU
// pixels at all; that is the whole reason toImage exists.
inline Graphics::Color colorAt(const Video::VideoFrame& frame, int x, int y)
{
    auto image = Video::toImage(frame);
    return image.isValid() ? image.at(x, y) : Graphics::Color {};
}

// A flat field survives H.264 well enough to compare against: it moves by a few
// levels at most, so a generous tolerance still tells test colours apart.
inline bool colorsMatch(const Graphics::Color& a, const Graphics::Color& b)
{
    return isNearColor(a, b, 0.15f);
}

// Every frame of a file, in presentation order, read back as images.
struct DecodedClip
{
    bool opened = false;
    Video::VideoInfo info;
    Vector<Graphics::Image> frames;
    Vector<double> times;
};

inline DecodedClip decodeClip(const FilePath& path)
{
    auto clip = DecodedClip {};
    auto decoder = Video::makeDecoder();

    clip.opened = decoder->open(path);
    if (!clip.opened)
        return clip;

    clip.info = decoder->info();

    auto frame = Video::VideoFrame {};
    while (decoder->nextFrame(frame))
    {
        clip.times.push_back(frame.seconds());
        clip.frames.push_back(Video::toImage(frame));
    }

    return clip;
}
} // namespace VideoTests
