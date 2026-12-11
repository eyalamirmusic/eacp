#pragma once

#include <eacp/Core/App/App.h>
#include <eacp/Core/Maths/Maths.h>
#include <eacp/Video/Decode/Player.h>
#include <eacp/Video/SyntheticClip.h>
#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <atomic>
#include <cmath>

namespace VideoTests
{
using namespace eacp;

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
} // namespace VideoTests
