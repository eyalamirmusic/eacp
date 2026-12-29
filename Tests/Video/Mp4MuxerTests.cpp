#include "Mp4MuxerCommon.h"

#include <algorithm>
#include <string_view>

namespace Mp4MuxerTests
{
using namespace nano;

auto tMuxesVideoOnly = test("Mp4Muxer/videoOnlyRoundTrip") = []
{
    auto muxed = MuxedFile {};
    auto& muxer = muxed.muxer;
    check(muxer.open(muxed.file.path(), videoSpec()));

    auto nals = Vector<Bytes> {
        idrNal(1), deltaNal(2), deltaNal(3, 300), idrNal(4), deltaNal(5)};
    auto times = Vector<std::int64_t> {0, 33, 50, 150, 151};

    for (auto i = 0; i < nals.size(); ++i)
    {
        auto isKeyframe = i == 0 || i == 3;
        auto unit = isKeyframe ? keyframeUnit(nals[i]) : deltaUnit(nals[i]);
        check(appendVideo(muxer, unit, times[i], 40));
    }

    check(muxer.finish());
    check(!muxer.isOpen());
    check(muxed.load());

    auto& demuxer = muxed.demuxer;
    auto& samples = demuxer.samples();
    check(samples.size() == nals.size());

    auto durations = Vector<std::uint32_t> {33, 17, 100, 1, 40};

    for (auto i = 0; i < samples.size(); ++i)
    {
        check(sameBytes(demuxer.sampleBytes(i), lengthPrefixed(nals[i])));
        check(samples[i].presentationTime == times[i]);
        check(samples[i].duration == durations[i]);
        check(samples[i].keyframe == (i == 0 || i == 3));
    }

    auto& track = demuxer.track();
    check(track.codec == Video::Mp4Codec::H264);
    check(track.width == 640);
    check(track.height == 360);
    check(track.timescale == 1000);
    check(track.duration == 191);
    check(
        track.codecConfig
        == joined(
            {{1, 0x42, 0xC0, 0x1E, 0xFF, 0xE1, 0, 6}, testSps, {1, 0, 4}, testPps}));
    check(!demuxer.audioTrack().present);
    check(muxed.track(1).empty());
};

auto tMuxesVideoAndAudio = test("Mp4Muxer/videoAndAudioRoundTrip") = []
{
    auto muxed = MuxedFile {};
    auto& muxer = muxed.muxer;
    check(muxer.open(muxed.file.path(), videoAndAudioSpec()));

    auto audioFrame = [](int index)
    {
        auto frame = Bytes {};
        frame.resize(10 + index, static_cast<std::uint8_t>(0x80 + index));
        return frame;
    };

    constexpr auto pairCount = 8;

    for (auto i = 0; i < pairCount; ++i)
    {
        auto fill = static_cast<std::uint8_t>(i + 1);
        auto unit = i == 0 ? keyframeUnit(idrNal(fill)) : deltaUnit(deltaNal(fill));
        check(appendVideo(muxer, unit, i * 20, 20));
        auto frame = audioFrame(i);
        check(muxer.appendAudio(frame, i * 1024));
    }

    check(muxer.finish());
    check(muxed.load());

    auto& demuxer = muxed.demuxer;
    check(demuxer.samples().size() == pairCount);
    check(sameBytes(demuxer.sampleBytes(7), lengthPrefixed(deltaNal(8))));

    auto& audio = demuxer.audioTrack();
    check(audio.present);
    check(audio.sampleRate == 48000);
    check(audio.numChannels == 2);
    check(audio.timescale == 48000);
    check(audio.duration == pairCount * 1024);

    auto sizes = muxed.sampleTable(1, "stsz");
    auto audioOffsets = muxed.sampleTable(1, "stco");
    auto videoOffsets = muxed.sampleTable(0, "stco");
    check(readBE(sizes, 8, 4) == pairCount);
    check(readBE(audioOffsets, 4, 4) == pairCount);
    check(readBE(videoOffsets, 4, 4) == pairCount);

    for (auto i = 0; i < pairCount; ++i)
    {
        auto expected = audioFrame(i);
        auto offset = (int) readBE(audioOffsets, 8 + 4 * i, 4);
        check(readBE(sizes, 12 + 4 * i, 4) == (std::uint64_t) expected.size());
        check(sameBytes(muxed.bytes().subspan(offset, expected.size()), expected));
        check((int) readBE(videoOffsets, 8 + 4 * i, 4) < offset);
    }

    check(muxed.sampleTable(1, "stss").empty());

    constexpr auto audioEntrySize = 28;
    auto entry = boxAt(muxed.sampleTable(1, "stsd").subspan(8), {"mp4a"});
    auto esds = boxAt(entry.subspan(audioEntrySize), {"esds"});
    auto configDescriptor = joined({{5, 2}, stereo48kConfig});
    check(!std::ranges::search(esds, configDescriptor).empty());
};

auto tSplitsLongSingleTrackChunks = test("Mp4Muxer/startsChunkEverySecond") = []
{
    auto muxed = MuxedFile {};
    check(muxed.muxer.open(muxed.file.path(), videoSpec()));
    check(appendVideo(muxed.muxer, keyframeUnit(idrNal(1)), 0, 100));

    for (auto i = 1; i < 35; ++i)
        check(appendVideo(muxed.muxer,
                          deltaUnit(deltaNal(static_cast<std::uint8_t>(i + 1))),
                          i * 100,
                          100));

    check(muxed.muxer.finish());
    check(muxed.load());
    check(readBE(muxed.sampleTable(0, "stco"), 4, 4) > 1);

    for (auto i = 1; i < 35; ++i)
        check(sameBytes(muxed.demuxer.sampleBytes(i),
                        lengthPrefixed(deltaNal(static_cast<std::uint8_t>(i + 1)))));
};

auto tConvertsStartCodes = test("Mp4Muxer/convertsMixedStartCodes") = []
{
    auto muxed = MuxedFile {};
    check(muxed.muxer.open(muxed.file.path(), videoSpec()));

    auto delimiter = Bytes {0x09, 0x10};
    auto sei = Bytes {0x06, 0x05, 0x01, 0x00, 0x80};
    auto emulationPrevented = Bytes {0x65, 0, 0, 3, 1, 0, 0, 3, 0, 9};
    auto trailingZeros = Bytes {0, 0, 0};

    check(appendVideo(muxed.muxer,
                      joined({startCode4(),
                              delimiter,
                              startCode4(),
                              testSps,
                              startCode3(),
                              testPps,
                              startCode3(),
                              sei,
                              startCode3(),
                              emulationPrevented,
                              startCode4(),
                              idrNal(9),
                              trailingZeros}),
                      0,
                      10));
    check(muxed.muxer.finish());
    check(muxed.load());

    check(sameBytes(muxed.demuxer.sampleBytes(0),
                    joined({lengthPrefixed(sei),
                            lengthPrefixed(emulationPrevented),
                            lengthPrefixed(idrNal(9))})));
};

auto tTakesSeparateParameterSets = test("Mp4Muxer/parameterSetsInOwnCall") = []
{
    auto muxed = MuxedFile {};
    check(muxed.muxer.open(muxed.file.path(), videoSpec()));

    check(appendVideo(
        muxed.muxer, joined({startCode4(), testSps, startCode4(), testPps}), 0, 0));
    check(appendVideo(muxed.muxer, deltaUnit(idrNal(1)), 0, 10));
    check(muxed.muxer.finish());
    check(muxed.load());
    check(muxed.demuxer.samples().size() == 1);
};

auto tWritesHighProfileConfig = test("Mp4Muxer/highProfileConfig") = []
{
    auto sets = Video::Mp4::AvcParameterSets {};
    auto idZeroChroma420Depth8 = std::uint8_t {0b10101101};
    auto highSps = Bytes {0x67, 100, 0, 40, idZeroChroma420Depth8};
    check(sets.add(highSps));
    check(sets.add(testPps));

    auto config = sets.makeAvcConfig();
    auto tail = Bytes {0xFD, 0xF8, 0xF8, 0};
    auto tailStart = config.size() - tail.size();
    check(sameBytes(ByteSpan {config}.subspan(tailStart), tail));
};

auto tDelaysLateTrack = test("Mp4Muxer/lateTrackGetsEditList") = []
{
    auto muxed = MuxedFile {};
    check(muxed.muxer.open(muxed.file.path(), videoAndAudioSpec()));
    check(appendVideo(muxed.muxer, keyframeUnit(idrNal(1)), 0, 1000));
    check(muxed.muxer.appendAudio(stereo48kConfig, 24000));
    check(muxed.muxer.finish());
    check(muxed.load());

    check(boxAt(muxed.track(0), {"edts"}).empty());

    auto edits = boxAt(muxed.track(1), {"edts", "elst"});
    check(readBE(edits, 4, 4) == 2);
    check(readBE(edits, 8, 4) == 500);
    check(readBE(edits, 12, 4) == 0xFFFFFFFF);
    check(readBE(edits, 24, 4) == 0);
};

auto tSkipsPriming = test("Mp4Muxer/primingIsSkippedByAnEditList") = []
{
    auto spec = videoAndAudioSpec();
    spec.audio->primingFrames = 1600;

    auto muxWithAudioAt = [&](MuxedFile& muxed, std::int64_t firstTime)
    {
        auto& muxer = muxed.muxer;
        check(muxer.open(muxed.file.path(), spec));
        check(appendVideo(muxer, keyframeUnit(idrNal(1)), 0, 40));
        check(muxer.appendAudio(stereo48kConfig, firstTime));
        check(muxer.appendAudio(stereo48kConfig, firstTime + 1024));
        check(muxer.appendAudio(stereo48kConfig, firstTime + 2048, 512));
        check(muxer.finish());
        check(muxed.load());
        check(muxed.demuxer.audioTrack().duration == 2560);
    };

    constexpr auto playedMilliseconds = 20;

    auto onTime = MuxedFile {};
    muxWithAudioAt(onTime, 0);
    check(boxAt(onTime.track(0), {"edts"}).empty());

    auto edits = boxAt(onTime.track(1), {"edts", "elst"});
    check(edits.size() == 20);
    check(readBE(edits, 4, 4) == 1);
    check(readBE(edits, 8, 4) == playedMilliseconds);
    check(readBE(edits, 12, 4) == 1600);
    check(readBE(boxAt(onTime.track(1), {"tkhd"}), 20, 4) == playedMilliseconds);
    check(readBE(boxAt(onTime.bytes(), {"moov", "mvhd"}), 16, 4) == 40);

    auto late = MuxedFile {};
    muxWithAudioAt(late, 24000);

    edits = boxAt(late.track(1), {"edts", "elst"});
    check(edits.size() == 32);
    check(readBE(edits, 4, 4) == 2);
    check(readBE(edits, 8, 4) == 500);
    check(readBE(edits, 12, 4) == 0xFFFFFFFF);
    check(readBE(edits, 20, 4) == playedMilliseconds);
    check(readBE(edits, 24, 4) == 1600);
    check(readBE(boxAt(late.bytes(), {"moov", "mvhd"}), 16, 4)
          == 500 + playedMilliseconds);
};

auto tPicksBrand = test("Mp4Muxer/extensionPicksBrand") = []
{
    auto brandFor = [](std::string_view extension)
    {
        auto file = TemporaryFile {extension};
        auto muxer = Video::Mp4Muxer {};
        check(muxer.open(file.path(), videoSpec()));
        check(appendVideo(muxer, keyframeUnit(idrNal(1)), 0, 10));
        check(muxer.finish());

        auto demuxer = Video::Mp4Demuxer {};
        check(demuxer.open(file.path()));
        return Files::readFile(file.path()).substr(8, 4);
    };

    check(brandFor(".mp4") == "mp42");
    check(brandFor(".MP4") == "mp42");
    check(brandFor(".mov") == "qt  ");
};

auto tUses64BitSizes = test("Mp4Muxer/uses64BitMediaDataSize") = []
{
    auto muxed = MuxedFile {};
    check(muxed.muxer.open(muxed.file.path(), videoSpec()));
    check(appendVideo(muxed.muxer, keyframeUnit(idrNal(1)), 0, 10));
    check(muxed.muxer.finish());
    check(muxed.load());

    auto bytes = muxed.bytes();
    auto start = (int) readBE(bytes, 0, 4);
    check(readBE(bytes, start, 4) == 1);
    check(readBE(bytes, start + 8, 8)
          == 16 + (std::uint64_t) lengthPrefixed(idrNal(1)).size());
};

auto tUsesCo64PastFourGigabytes = test("Mp4Muxer/usesCo64PastFourGigabytes") = []
{
    constexpr auto fourGigabytes = std::uint64_t {1} << 32;

    auto movie = Video::Mp4::Movie {};
    auto& tables = movie.video.tables;
    tables.timescale = 1000;
    tables.sampleSizes = {10, 10};
    tables.sampleDurations = {20, 20};
    tables.keyframes = {1};
    tables.chunks = {{48, 1}, {fourGigabytes + 5, 1}};

    auto offsetsIn = [&](std::string_view type)
    {
        auto bytes = Video::Mp4::makeMovieBox(movie);
        auto payload = boxAt(bytes, {"moov", "trak", "mdia", "minf", "stbl", type});
        auto copy = Bytes {};
        copy.addFrom(payload);
        return copy;
    };

    check(offsetsIn("stco").empty());
    auto large = offsetsIn("co64");
    check(readBE(large, 4, 4) == 2);
    check(readBE(large, 8, 8) == 48);
    check(readBE(large, 16, 8) == fourGigabytes + 5);

    tables.chunks = {{48, 1}, {fourGigabytes - 1, 1}};
    check(offsetsIn("co64").empty());
    auto small = offsetsIn("stco");
    check(readBE(small, 12, 4) == fourGigabytes - 1);
};

auto tRejectsBadSamples = test("Mp4Muxer/rejectsBadSamplesAndCarriesOn") = []
{
    auto muxed = MuxedFile {};
    auto& muxer = muxed.muxer;
    check(muxer.open(muxed.file.path(), videoAndAudioSpec()));

    check(!appendVideo(muxer, deltaUnit(idrNal(1)), 0, 10));
    check(!appendVideo(muxer,
                       joined({startCode4(),
                               testSps,
                               startCode4(),
                               testPps,
                               startCode4(),
                               deltaNal(1)}),
                       0,
                       10));
    check(!appendVideo(muxer, keyframeUnit(idrNal(1)), -1, 10));
    check(appendVideo(muxer, keyframeUnit(idrNal(1)), 5, 10));
    check(!appendVideo(muxer, deltaUnit(deltaNal(2)), 5, 10));
    check(!appendVideo(muxer, deltaNal(2), 20, 10));

    auto otherSps = testSps;
    otherSps.back() = 0xB0;
    check(!appendVideo(
        muxer, joined({startCode4(), otherSps, startCode4(), idrNal(3)}), 20, 10));

    check(!muxer.appendAudio(ByteSpan {}, 0));
    check(appendVideo(muxer, deltaUnit(deltaNal(2)), 20, 10));
    check(muxer.finish());
    check(!muxer.finish());

    check(muxed.load());
    check(muxed.demuxer.samples().size() == 2);
    check(!muxed.demuxer.audioTrack().present);
};

auto tRejectsBadSpecs = test("Mp4Muxer/rejectsBadSpecs") = []
{
    auto file = TemporaryFile {".mp4"};
    auto muxer = Video::Mp4Muxer {};

    check(!muxer.open(file.path(), {}));

    auto spec = videoAndAudioSpec();
    auto surround48k = Bytes {0x11, 0xB0};
    spec.audio->audioSpecificConfig = surround48k;
    check(!muxer.open(file.path(), spec));

    spec.audio->audioSpecificConfig = {};
    check(!muxer.open(file.path(), spec));

    auto mono44k = Bytes {0x12, 0x08};
    spec.audio->audioSpecificConfig = mono44k;
    check(muxer.open(file.path(), spec));
};

auto tReportsUnwritablePath = test("Mp4Muxer/reportsUnwritablePath") = []
{
    auto file = TemporaryFile {};
    Files::writeFile(file.path(), "not a directory");

    auto muxer = Video::Mp4Muxer {};
    check(!muxer.open(file.path() / "clip.mp4", videoSpec()));
    check(!muxer.isOpen());
    check(!appendVideo(muxer, keyframeUnit(idrNal(1)), 0, 10));
    check(!muxer.finish());
};

auto tSurvivesAbandoning = test("Mp4Muxer/survivesAbandoning") = []
{
    auto file = TemporaryFile {".mp4"};

    {
        auto muxer = Video::Mp4Muxer {};
        check(muxer.open(file.path(), videoSpec()));
        check(appendVideo(muxer, keyframeUnit(idrNal(1)), 0, 10));
    }

    check(!Video::Mp4Demuxer {}.open(file.path()));

    auto withoutSamples = Video::Mp4Muxer {};
    check(withoutSamples.open(file.path(), videoSpec()));
    check(!withoutSamples.finish());
};

Bytes annexBFromLengthPrefixed(ByteSpan sample)
{
    auto out = Bytes {};

    for (auto offset = 0; offset + 4 <= sample.size();)
    {
        auto size = (int) readBE(sample, offset, 4);
        out.addFrom(startCode4());
        out.addFrom(sample.subspan(offset + 4, size));
        offset += 4 + size;
    }

    return out;
}

Bytes annexBParameterSets(const Bytes& avcConfig)
{
    auto out = Bytes {};
    auto offset = 5;

    for (auto countMask: {0x1F, 0xFF})
    {
        auto count = avcConfig[offset++] & countMask;

        for (auto i = 0; i < count; ++i)
        {
            auto size = (int) readBE(avcConfig, offset, 2);
            out.addFrom(startCode4());
            out.addFrom(ByteSpan {avcConfig}.subspan(offset + 2, size));
            offset += 2 + size;
        }
    }

    return out;
}

// The platform decoder has to accept the file, not just our own demuxer.
auto tRemuxedClipDecodes =
    VideoTests::codecTest("Mp4Muxer/platformDecodesRemuxedClip") = []
{
    auto sourcePath = Video::cachedSyntheticClip(VideoTests::smallTestClip());
    auto source = Video::Mp4Demuxer {};
    check(source.open(sourcePath));

    auto& track = source.track();
    auto original = VideoTests::decodeClip(sourcePath);
    check(!original.frames.empty());

    for (auto extension: {".mp4", ".mov"})
    {
        auto file = TemporaryFile {extension};
        auto muxer = Video::Mp4Muxer {};
        check(muxer.open(file.path(),
                         {.video = {.width = track.width,
                                    .height = track.height,
                                    .timescale = track.timescale}}));
        check(appendVideo(muxer, annexBParameterSets(track.codecConfig), 0, 0));

        auto movieStart = source.samples()[0].presentationTime;
        auto keptTimes = Vector<double> {};
        auto lastTime = std::int64_t {-1};

        // The platform encoder may use B-frames, which nothing left depends on
        // once they are skipped.
        for (auto i = 0; i < source.samples().size(); ++i)
        {
            auto& sample = source.samples()[i];
            auto time = sample.presentationTime - movieStart;

            if (time <= lastTime)
                continue;

            check(appendVideo(muxer,
                              annexBFromLengthPrefixed(source.sampleBytes(i)),
                              time,
                              sample.duration));
            keptTimes.push_back(source.toSeconds(time));
            lastTime = time;
        }

        check(muxer.finish());

        auto remuxed = VideoTests::decodeClip(file.path());
        check(remuxed.opened);
        check(remuxed.info.width == track.width);
        check(remuxed.info.height == track.height);
        check(remuxed.frames.size() == keptTimes.size());

        for (auto i = 0; i < remuxed.frames.size(); ++i)
        {
            auto time = remuxed.times[i];
            check(Maths::nearlyEqual(time, keptTimes[i], 0.001));

            auto isSameTime = [&](double other)
            { return Maths::nearlyEqual(time, other, 0.001); };
            auto match = std::ranges::find_if(original.times, isSameTime);
            check(match != original.times.end());

            if (match == original.times.end())
                continue;

            auto& source = original.frames[(int) (match - original.times.begin())];
            check(VideoTests::colorsMatch(remuxed.frames[i].at(0, 0),
                                          source.at(0, 0)));
        }
    }
};
} // namespace Mp4MuxerTests
