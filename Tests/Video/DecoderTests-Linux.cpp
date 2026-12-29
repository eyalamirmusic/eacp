#include "AvcSamples.h"
#include "Mp4MuxerCommon.h"

#include <eacp/TestSupport/LogCapture.h>

#include <eacp/Core/Utils/Environment.h>
#include <eacp/Video/Encode/OpenH264-Linux.h>
#include <eacp/Video/Encoder.h>

using namespace nano;

namespace DecoderTests
{
using namespace eacp;
using VideoTests::codecTest;
using VideoTests::colorAt;
using VideoTests::colorsMatch;

constexpr auto missingLibrary = "/nonexistent/libopenh264.so.8";
constexpr auto fps = 10;
constexpr auto numPictures = 50;

// Longer than two keyframe intervals.
const FilePath& longClip()
{
    static const auto path = Video::cachedSyntheticClip(
        {.width = 320, .height = 240, .fps = fps, .duration = numPictures / fps});
    return path;
}

bool showsPicture(const Video::VideoFrame& frame, int index)
{
    return Maths::nearlyEqual(frame.seconds(), (double) index / fps, 0.001)
           && colorsMatch(colorAt(frame, 0, 0), Video::syntheticFrameColor(index));
}

struct OpenedClip
{
    explicit OpenedClip(const FilePath& path) { check(decoder->open(path)); }

    // The picture's index, or -1 when there is no next one.
    int next()
    {
        if (!decoder->nextFrame(frame))
            return -1;

        return (int) std::lround(frame.seconds() * fps);
    }

    OwningPointer<Video::Decoder> decoder = Video::makeDecoder();
    Video::VideoFrame frame;
};

// The long clip with bytes of one sample changed.
struct DamagedClip
{
    template <typename Damage>
    DamagedClip(int sample, const Damage& damage)
    {
        auto demuxer = Video::Mp4Demuxer {};
        check(demuxer.open(longClip()));
        auto range = demuxer.samples()[sample].byteRange;
        auto bytes = Files::readFile(longClip());

        damage(Span<char> {bytes}.subspan((int) range.start, (int) range.length));
        Files::writeFile(file.path(), bytes);
    }

    TemporaryFile file {".mp4"};
};

auto tSeeksBetweenKeyframes = codecTest("LinuxDecoder/seeksBetweenKeyframes") = []
{
    auto clip = OpenedClip {longClip()};

    for (auto index: {27, 13, 49, 0, 40, 39, 21, 20, 19})
    {
        for (auto offset: {0.0, 0.04})
        {
            clip.decoder->seek((double) index / fps + offset,
                               Video::SeekMode::Accurate);

            for (auto next = index; next < std::min(index + 3, numPictures); ++next)
            {
                check(clip.next() == next);
                check(showsPicture(clip.frame, next));
            }
        }
    }
};

auto tSeeksToKeyframes = codecTest("LinuxDecoder/keyframeSeekStartsAtIt") = []
{
    auto clip = OpenedClip {longClip()};
    auto demuxer = Video::Mp4Demuxer {};
    check(demuxer.open(longClip()));

    for (auto index: {27, 13, 49, 0})
    {
        auto keyframe = index;

        while (!demuxer.samples()[keyframe].keyframe)
            --keyframe;

        clip.decoder->seek((double) index / fps, Video::SeekMode::Keyframe);
        check(clip.next() == keyframe);
        check(showsPicture(clip.frame, keyframe));
    }
};

auto tSeeksPastEnd = codecTest("LinuxDecoder/seekClearsTheEndOfTheStream") = []
{
    auto clip = OpenedClip {longClip()};

    clip.decoder->seek(100.0, Video::SeekMode::Accurate);
    check(clip.next() == -1);
    check(clip.next() == -1);

    clip.decoder->seek(-1.0, Video::SeekMode::Accurate);

    for (auto index = 0; index < numPictures; ++index)
        check(clip.next() == index);

    check(clip.next() == -1);

    clip.decoder->seek(4.9, Video::SeekMode::Accurate);
    check(clip.next() == numPictures - 1);
};

auto tFramesOutlive = codecTest("LinuxDecoder/framesOutliveTheDecoder") = []
{
    auto first = Video::VideoFrame {};

    {
        auto clip = OpenedClip {longClip()};
        check(clip.next() == 0);
        first = clip.frame;

        while (clip.next() >= 0)
        {
        }
    }

    check(first.format() == Video::FramePixelFormat::NV12);
    check(first.info().yuvMatrix == Video::YuvMatrix::BT709);
    check(!first.info().fullRangeYuv);
    check(showsPicture(first, 0));
};

auto tReportsInfo = codecTest("LinuxDecoder/reportsTheTrack") = []
{
    auto clip = OpenedClip {longClip()};
    auto info = clip.decoder->info();

    check(info.width == 320);
    check(info.height == 240);
    check(info.rotationDegrees == 0);
    check(Maths::nearlyEqual(info.duration, 5.0, 0.001));
    check(Maths::nearlyEqual(info.frameRate, 10.0, 0.001));
};

auto tLateVideo = codecTest("LinuxDecoder/lateVideoKeepsItsTime") = []
{
    constexpr auto sampleRate = 48000;

    auto file = TemporaryFile {".mp4"};
    auto encoder = Video::makeEncoder();
    auto spec = Video::EncoderSpec {};
    spec.video = {.width = 64, .height = 64, .bitrate = 500'000, .fps = fps};
    spec.audio = Video::AudioSpec {.sampleRate = sampleRate, .numChannels = 1};
    check(encoder->begin(file.path(), spec));

    auto silence = Vector<float> {};
    silence.resize(sampleRate);
    const auto* channel = silence.data();
    encoder->appendAudio(
        {.channels = &channel, .numChannels = 1, .numFrames = silence.size()}, 0.0);

    auto pixels = Graphics::ImageData {};
    pixels.resize(64 * 64 * 4, 128);
    auto image = Graphics::Image {64, 64, std::move(pixels)};

    for (auto index = 5; index < 10; ++index)
    {
        encoder->waitUntilReady(Time::MS {30'000});
        encoder->appendImage(image, (double) index / fps);
    }

    encoder->finish().waitFor(Time::MS {30'000});

    auto clip = OpenedClip {file.path()};
    check(Maths::nearlyEqual(clip.decoder->info().duration, 1.0, 0.02));

    for (auto index = 5; index < 10; ++index)
        check(clip.next() == index);

    check(clip.next() == -1);

    clip.decoder->seek(0.8, Video::SeekMode::Accurate);
    check(clip.next() == 8);
};

void checkStopsAt(const FilePath& path, int damagedSample, std::string_view reason)
{
    auto log = LogCapture {};
    auto clip = OpenedClip {path};

    for (auto index = 0; index < damagedSample; ++index)
    {
        check(clip.next() == index);
        check(showsPicture(clip.frame, index));
    }

    check(clip.next() == -1);
    check(clip.next() == -1);
    check(log.saw(Strings::format("sample {}: {}", damagedSample, reason)));
    check(log.count("decoding stops") == 1);

    clip.decoder->seek(0.3, Video::SeekMode::Accurate);
    check(clip.next() == 3);
    check(showsPicture(clip.frame, 3));

    clip.decoder->seek(4.2, Video::SeekMode::Accurate);
    check(clip.next() == 42);
    check(showsPicture(clip.frame, 42));
}

auto tCorruptPicture = codecTest("LinuxDecoder/corruptPictureStopsDecoding") = []
{
    constexpr auto nalPrefixAndHeader = 5;

    auto clip = DamagedClip {25,
                             [](Span<char> sample)
                             {
                                 for (auto& byte: sample.subspan(nalPrefixAndHeader))
                                     byte = 0;
                             }};

    checkStopsAt(clip.file.path(), 25, "OpenH264 reports error");
};

auto tCorruptLength = codecTest("LinuxDecoder/corruptNalLengthStopsDecoding") = []
{
    auto clip = DamagedClip {25, [](Span<char> sample) { sample[0] = '\x7F'; }};

    checkStopsAt(clip.file.path(), 25, "its NAL unit lengths are wrong");
};

// A movie whose track claims a format and holds one keyframe that is not decoded.
bool opensTrackWith(const Vector<std::uint8_t>& sps)
{
    using namespace Mp4MuxerTests;

    auto muxed = MuxedFile {};
    check(muxed.muxer.open(muxed.file.path(), videoSpec()));

    auto unit = joined({startCode4(),
                        sps,
                        startCode4(),
                        VideoTests::testPictureParameterSet,
                        startCode4(),
                        idrNal(1)});
    check(appendVideo(muxed.muxer, unit, 0, 100));
    check(muxed.muxer.finish());

    auto decoder = Video::makeDecoder();
    auto frame = Video::VideoFrame {};
    auto opened = decoder->open(muxed.file.path());

    if (!opened)
        check(!decoder->nextFrame(frame));

    return opened;
}

auto tUnsupportedFormats = test("LinuxDecoder/unsupportedFormatsFailToOpen") = []
{
    auto log = LogCapture {};

    check(!opensTrackWith(VideoTests::interlacedSps));
    check(log.saw("interlaced video is not supported"));

    check(!opensTrackWith(VideoTests::tenBitSps));
    check(log.saw("more than 8 bits per sample is not supported"));

    check(!opensTrackWith(VideoTests::monochromeSps));
    check(log.saw("monochrome video is not supported"));
};

auto tBSlice = codecTest("LinuxDecoder/bSliceStopsDecoding") = []
{
    constexpr auto nalPrefixSize = 4;

    // The first slice of its picture, of type 6: B alone.
    auto clip = DamagedClip {25,
                             [](Span<char> sample)
                             {
                                 sample[nalPrefixSize] = '\x01';
                                 sample[nalPrefixSize + 1] = '\x9C';
                             }};

    checkStopsAt(clip.file.path(), 25, "it has B-frames");
};

// Five samples, the first of which is shown last.
FilePath writeReorderedMovie(const TemporaryFile& file)
{
    using namespace Mp4MuxerTests;

    constexpr auto numKeyframes = 4;
    constexpr auto duration = 100;

    auto muxer = Video::Mp4Muxer {};
    check(muxer.open(file.path(), videoSpec()));

    for (auto index = 0; index < numKeyframes; ++index)
    {
        auto unit = joined({startCode4(),
                            VideoTests::highFullRangeBt601Sps,
                            startCode4(),
                            VideoTests::testPictureParameterSet,
                            startCode4(),
                            idrNal(1)});
        check(appendVideo(muxer, unit, index * duration, duration));
    }

    check(appendVideo(muxer,
                      joined({startCode4(), Bytes {0x41, 0x9A, 1, 1}}),
                      numKeyframes * duration,
                      duration));
    check(muxer.finish());

    // The table of four keyframes has the size of a ctts box with two entries.
    auto bytes = Files::readFile(file.path());
    auto tag = bytes.find("stss");
    check(tag != std::string::npos);

    auto ctts = std::string {"ctts"};

    for (auto value: {0, 2, 1, 1000, 4, 0})
        for (auto shift: {24, 16, 8, 0})
            ctts.push_back(static_cast<char>(value >> shift));

    bytes.replace(tag, ctts.size(), ctts);
    Files::writeFile(file.path(), bytes);
    return file.path();
}

auto tReorderedMovie = test("LinuxDecoder/movieWithBFramesFailsToOpen") = []
{
    auto file = TemporaryFile {".mp4"};
    auto path = writeReorderedMovie(file);

    auto demuxer = Video::Mp4Demuxer {};
    check(demuxer.open(path));
    check(demuxer.samples().size() == 5);
    check(demuxer.samples()[0].presentationTime
          > demuxer.samples()[4].presentationTime);

    auto log = LogCapture {};
    auto decoder = Video::makeDecoder();
    check(!decoder->open(path));
    check(log.saw("it has B-frames"));
};

auto tMissingLibrary = test("LinuxDecoder/missingLibraryIsReported") = []
{
    auto path = ScopedEnv {Video::openH264PathVariable, missingLibrary};
    auto log = LogCapture {};

    check(!opensTrackWith(VideoTests::highFullRangeBt601Sps));
    check(log.saw(missingLibrary));
    check(log.saw(Video::openH264PathVariable));
};

auto tStubLibrary = test("LinuxDecoder/stubLibraryIsReported") = []
{
    auto path = ScopedEnv {Video::openH264PathVariable, EACP_OPENH264_STUB_PATH};
    auto log = LogCapture {};

    check(!opensTrackWith(VideoTests::highFullRangeBt601Sps));
    check(log.saw("creates no decoder"));
};

auto tNotAMovie = test("LinuxDecoder/fileThatIsNoMovieFailsToOpen") = []
{
    auto file = TemporaryFile {".mp4"};
    Files::writeFile(file.path(), "not a movie at all");

    auto decoder = Video::makeDecoder();
    auto frame = Video::VideoFrame {};

    check(!decoder->open(file.path()));
    check(!decoder->nextFrame(frame));
    decoder->seek(1.0, Video::SeekMode::Accurate);
    check(!decoder->nextFrame(frame));
    check(decoder->info().width == 0);
};
} // namespace DecoderTests
