#include "Mp4MuxerCommon.h"

#include <eacp/TestSupport/LogCapture.h>

#include <eacp/Video/Encode/AacEncoder-Linux.h>

#include <limits>
#include <numbers>

namespace AacEncoderTests
{
using namespace nano;
using namespace eacp;
using Mp4MuxerTests::Bytes;
using Mp4MuxerTests::ByteSpan;

struct PlanarSignal
{
    template <typename MakeSample>
    PlanarSignal(int numChannels, int numFramesToUse, MakeSample&& makeSample)
        : numFrames(numFramesToUse)
    {
        for (auto channel = 0; channel < numChannels; ++channel)
        {
            auto& samples = channels.create();
            samples.resize(numFrames);

            for (auto frame = 0; frame < numFrames; ++frame)
                samples[frame] = makeSample(channel, frame);
        }
    }

    Vector<Vector<float>> channels;
    int numFrames = 0;
};

PlanarSignal sine(int numChannels, int numFrames, float level = 0.5f)
{
    return {numChannels,
            numFrames,
            [&](int channel, int frame)
            {
                auto phase = 2.0 * std::numbers::pi * (channel + 1) * 0.01 * frame;
                return level * static_cast<float>(std::sin(phase));
            }};
}

PlanarSignal constant(int numChannels, int numFrames, float value)
{
    return {numChannels, numFrames, [&](int, int) { return value; }};
}

struct StoredFrame
{
    bool operator==(const StoredFrame&) const = default;

    Bytes bytes;
    std::int64_t time = 0;
    std::uint32_t duration = 0;
};

using StoredFrames = Vector<StoredFrame>;

Video::AacFrameCallback storeInto(StoredFrames& frames)
{
    return [&frames](const Video::EncodedAacFrame& frame)
    {
        auto bytes = Bytes {};
        bytes.addFrom(frame.bytes);
        frames.push_back({std::move(bytes), frame.presentationTime, frame.duration});
    };
}

bool encodeInChunks(Video::AacEncoder& encoder,
                    const PlanarSignal& signal,
                    const Vector<int>& chunkSizes,
                    StoredFrames& frames)
{
    auto position = 0;
    auto chunk = 0;

    while (position < signal.numFrames)
    {
        auto size = std::min(chunkSizes[chunk++ % chunkSizes.size()],
                             signal.numFrames - position);
        auto pointers = Vector<const float*> {};

        for (auto& channel: signal.channels)
            pointers.push_back(channel.data() + position);

        auto buffer = Video::AudioBuffer {.channels = pointers.data(),
                                          .numChannels = pointers.size(),
                                          .numFrames = size};

        if (!encoder.encode(buffer, storeInto(frames)))
            return false;

        position += size;
    }

    return true;
}

StoredFrames encodeAll(const Video::AudioSpec& spec,
                       const PlanarSignal& signal,
                       const Vector<int>& chunkSizes = {4096})
{
    auto encoder = Video::AacEncoder {};
    auto frames = StoredFrames {};

    check(encoder.begin(spec));
    check(encodeInChunks(encoder, signal, chunkSizes, frames));
    check(encoder.finish(storeInto(frames)));
    check(!encoder.isRunning());
    return frames;
}

std::int64_t totalDuration(const StoredFrames& frames)
{
    return frames.empty() ? 0 : frames.back().time + frames.back().duration;
}

int totalBytes(const StoredFrames& frames)
{
    auto total = 0;

    for (auto& frame: frames)
        total += frame.bytes.size();

    return total;
}

void checkTiming(const StoredFrames& frames, int numInputFrames)
{
    auto expectedEnd = std::int64_t {numInputFrames} + Video::aacPrimingFrames;
    check(totalDuration(frames) == expectedEnd);

    for (auto i = 0; i < frames.size(); ++i)
    {
        check(!frames[i].bytes.empty());
        check(frames[i].time == std::int64_t {i} * Video::aacFrameLength);

        if (i + 1 < frames.size())
            check(frames[i].duration == Video::aacFrameLength);
    }
}

auto tConfigBytes = test("AacEncoder/audioSpecificConfig") = []
{
    auto configFor = [](int sampleRate, int numChannels)
    {
        auto encoder = Video::AacEncoder {};
        check(encoder.begin({.sampleRate = sampleRate, .numChannels = numChannels}));
        return encoder.audioSpecificConfig();
    };

    check(configFor(44100, 1) == Bytes {0x12, 0x08});
    check(configFor(44100, 2) == Bytes {0x12, 0x10});
    check(configFor(48000, 1) == Bytes {0x11, 0x88});
    check(configFor(48000, 2) == Bytes {0x11, 0x90});
};

auto tChunkSizes = test("AacEncoder/chunkSizesDoNotChangeTheOutput") = []
{
    constexpr auto numFrames = 10'007;
    auto signal = sine(2, numFrames);
    auto whole = encodeAll({}, signal, {numFrames});

    checkTiming(whole, numFrames);
    check(whole.size() == 12);
    check(encodeAll({}, signal, {1}) == whole);
    check(encodeAll({}, signal, {1024}) == whole);
    check(encodeAll({}, signal, {1, 480, 1023, 1025, 37, 3000}) == whole);
};

auto tFramesArriveAsTheyFill = test("AacEncoder/framesArriveAsTheyFill") = []
{
    auto encoder = Video::AacEncoder {};
    auto frames = StoredFrames {};
    check(encoder.begin({}));

    check(encodeInChunks(encoder, sine(2, 1023), {1023}, frames));
    check(frames.empty());
    check(encodeInChunks(encoder, sine(2, 1), {1}, frames));
    check(frames.size() == 1);
    check(encodeInChunks(encoder, sine(2, 2048), {2048}, frames));
    check(frames.size() == 3);
};

auto tFlush = test("AacEncoder/finishFlushesBufferedAndDelayedAudio") = []
{
    for (auto numFrames: {1, 447, 448, 449, 1023, 1024, 1025, 1472, 1473, 48000})
        checkTiming(encodeAll({}, sine(2, numFrames)), numFrames);

    check(encodeAll({}, sine(2, 448)).size() == 2);
    check(encodeAll({}, sine(2, 449)).size() == 3);
    check(encodeAll({}, sine(2, 0)).empty());
};

auto tEveryFormat = test("AacEncoder/everyRateAndChannelCountHoldsItsBitrate") = []
{
    for (auto sampleRate: {44100, 48000})
    {
        for (auto numChannels: {1, 2})
        {
            for (auto bitrate: {0, 32'000 * numChannels, 128'000 * numChannels})
            {
                auto spec = Video::AudioSpec {.sampleRate = sampleRate,
                                              .numChannels = numChannels,
                                              .bitrate = bitrate};
                auto noise = std::uint32_t {1};
                auto signal =
                    PlanarSignal {numChannels,
                                  sampleRate * 2,
                                  [&](int, int)
                                  {
                                      noise = noise * 1664525u + 1013904223u;
                                      auto unit =
                                          static_cast<float>(noise >> 8) / (1 << 24);
                                      return unit - 0.5f;
                                  }};

                auto frames = encodeAll(spec, signal);
                checkTiming(frames, signal.numFrames);

                auto seconds =
                    static_cast<double>(totalDuration(frames)) / sampleRate;
                auto encodedBitrate = totalBytes(frames) * 8.0 / seconds;
                auto wanted = static_cast<double>(audioBitrateFor(spec));
                check(encodedBitrate > wanted * 0.8);
                check(encodedBitrate < wanted * 1.1);
            }
        }
    }
};

auto tExtremeBitrates = test("AacEncoder/bitratesOutOfRangeAreClamped") = []
{
    constexpr auto numFrames = 48000;
    auto signal = sine(2, numFrames);

    auto encodedAt = [&](int bitrate)
    { return encodeAll({.bitrate = bitrate}, signal); };

    check(encodedAt(1) == encodedAt(8'000));
    check(encodedAt(10'000'000) == encodedAt(320'000));
    checkTiming(encodedAt(1), numFrames);
};

auto tSilence = test("AacEncoder/silenceFillsTheTrack") = []
{
    constexpr auto numFrames = 48000;
    auto silence = encodeAll({}, constant(2, numFrames, 0.f));

    checkTiming(silence, numFrames);
    check(silence != encodeAll({}, sine(2, numFrames)));
    check(silence == encodeAll({}, constant(2, numFrames, 0.f), {333}));
};

auto tClipping = test("AacEncoder/inputIsClampedToFullScale") = []
{
    constexpr auto numFrames = 5000;
    constexpr auto infinity = std::numeric_limits<float>::infinity();
    constexpr auto notANumber = std::numeric_limits<float>::quiet_NaN();

    auto square = [](float level)
    {
        return PlanarSignal {2,
                             numFrames,
                             [&](int, int frame)
                             { return frame / 50 % 2 == 0 ? level : -level; }};
    };

    auto fullScale = encodeAll({}, square(1.f));
    checkTiming(fullScale, numFrames);
    check(encodeAll({}, square(1.5f)) == fullScale);
    check(encodeAll({}, square(infinity)) == fullScale);
    check(encodeAll({}, square(0.5f)) != fullScale);
    check(encodeAll({}, constant(2, numFrames, notANumber))
          == encodeAll({}, constant(2, numFrames, 0.f)));
};

auto tChannelMismatch = test("AacEncoder/channelsAreRepeatedOrDropped") = []
{
    constexpr auto numFrames = 5000;
    auto mono = sine(1, numFrames);
    auto stereo = sine(2, numFrames);
    auto bothSame = PlanarSignal {
        2, numFrames, [&](int, int frame) { return mono.channels[0][frame]; }};

    check(encodeAll({.numChannels = 2}, mono)
          == encodeAll({.numChannels = 2}, bothSame));
    check(encodeAll({.numChannels = 1}, stereo)
          == encodeAll({.numChannels = 1}, mono));
};

auto tRestart = test("AacEncoder/beginStartsAfresh") = []
{
    auto signal = sine(2, 5000);
    auto encoder = Video::AacEncoder {};
    auto abandoned = StoredFrames {};
    check(encoder.begin({}));
    check(encodeInChunks(encoder, constant(2, 1500, 1.f), {1500}, abandoned));

    auto frames = StoredFrames {};
    check(encoder.begin({}));
    check(encodeInChunks(encoder, signal, {700}, frames));
    check(encoder.finish(storeInto(frames)));
    check(frames == encodeAll({}, signal));
};

auto tRefusals = test("AacEncoder/refusesOtherFormatsAndCallsOutOfOrder") = []
{
    auto log = LogCapture {};
    auto encoder = Video::AacEncoder {};
    auto frames = StoredFrames {};

    check(!encoder.begin({.sampleRate = 22050}));
    check(log.saw("22050 Hz"));
    check(!encoder.begin({.numChannels = 0}));
    check(!encoder.begin({.numChannels = 6}));
    check(!encoder.isRunning());
    check(!encodeInChunks(encoder, sine(2, 2048), {2048}, frames));
    check(!encoder.finish(storeInto(frames)));
    check(frames.empty());
};

auto tMuxes = test("AacEncoder/muxedFramesComeBackUnchanged") = []
{
    using namespace Mp4MuxerTests;

    constexpr auto numFrames = 48'123;
    constexpr auto firstTime = 4800;

    auto encoder = Video::AacEncoder {};
    check(encoder.begin({}));

    auto spec = videoSpec();
    spec.audio = {.audioSpecificConfig = encoder.audioSpecificConfig(),
                  .primingFrames = Video::aacPrimingFrames};

    auto muxed = MuxedFile {};
    auto& muxer = muxed.muxer;
    check(muxer.open(muxed.file.path(), spec));
    check(appendVideo(muxer, keyframeUnit(idrNal(1)), 0, 1200));

    auto frames = StoredFrames {};
    check(encodeInChunks(encoder, sine(2, numFrames), {441}, frames));
    check(encoder.finish(storeInto(frames)));

    for (auto& frame: frames)
        check(
            muxer.appendAudio(frame.bytes, firstTime + frame.time, frame.duration));

    check(muxer.finish());
    check(muxed.load());

    auto& audio = muxed.demuxer.audioTrack();
    check(audio.present);
    check(audio.sampleRate == 48000);
    check(audio.numChannels == 2);
    check(audio.duration == numFrames + Video::aacPrimingFrames);

    auto sizes = muxed.sampleTable(1, "stsz");
    check((int) readBE(sizes, 8, 4) == frames.size());
    auto offset = (int) readBE(muxed.sampleTable(1, "stco"), 8, 4);

    for (auto i = 0; i < frames.size(); ++i)
    {
        auto size = (int) readBE(sizes, 12 + 4 * i, 4);
        check(size == frames[i].bytes.size());
        check(sameBytes(muxed.bytes().subspan(offset, size), frames[i].bytes));
        offset += size;
    }

    auto edits = boxAt(muxed.track(1), {"edts", "elst"});
    check(readBE(edits, 4, 4) == 2);
    check(readBE(edits, 8, 4) == 100);
    check(readBE(edits, 20, 4) == 1003);
    check(readBE(edits, 24, 4) == Video::aacPrimingFrames);
};
} // namespace AacEncoderTests
