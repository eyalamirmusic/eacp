#include "FileSizeLimit-Posix.h"
#include "MovieLayout.h"

#include <eacp/TestSupport/LogCapture.h>

#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/File.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/Graphics/Image/Image.h>
#include <eacp/UI/UI.h>
#include <eacp/Video/Encode/OpenH264-Linux.h>
#include <eacp/Video/Encoder.h>
#include <eacp/Video/VideoRecorder.h>

#include <numbers>

namespace EncoderTests
{
using namespace nano;
using namespace Mp4MuxerTests;
using VideoTests::encoderTest;

constexpr auto sampleRate = 48000;
constexpr auto missingLibrary = "/nonexistent/libopenh264.so.8";
constexpr auto generousTimeout = Time::MS {30'000};

Video::EncoderSpec specFor(int width, int height, int fps, bool withAudio)
{
    auto spec = Video::EncoderSpec {};
    spec.video = {
        .width = width, .height = height, .bitrate = 1'000'000, .fps = fps};

    if (withAudio)
        spec.audio = Video::AudioSpec {.sampleRate = sampleRate};

    return spec;
}

Graphics::Image flatImage(int width, int height, int level)
{
    auto pixels = Graphics::ImageData {};
    pixels.resize(width * height * 4, static_cast<std::uint8_t>(level));
    return {width, height, std::move(pixels)};
}

Graphics::Image noiseImage(int width, int height, std::uint32_t seed)
{
    auto pixels = Graphics::ImageData {};
    pixels.resize(width * height * 4);

    for (auto& byte: pixels)
    {
        seed = seed * 1664525u + 1013904223u;
        byte = static_cast<std::uint8_t>(seed >> 24);
    }

    return {width, height, std::move(pixels)};
}

struct Tone
{
    explicit Tone(int numFrames)
    {
        samples.resize(numFrames);
        channel = samples.data();

        for (auto frame = 0; frame < numFrames; ++frame)
            samples[frame] =
                0.3f * (float) std::sin(2.0 * std::numbers::pi * 0.01 * frame);
    }

    Tone(const Tone&) = delete;
    Tone& operator=(const Tone&) = delete;

    Video::AudioBuffer buffer() const
    {
        return {.channels = &channel, .numChannels = 1, .numFrames = samples.size()};
    }

    Vector<float> samples;
    const float* channel = nullptr;
};

struct Recording : MuxedFile
{
    explicit Recording(const Video::EncoderSpec& specToUse)
        : spec(specToUse)
    {
        check(encoder->begin(file.path(), spec));
    }

    void addPicture(double seconds)
    {
        encoder->waitUntilReady(generousTimeout);
        encoder->appendImage(
            flatImage(spec.video.width, spec.video.height, numPictures * 3 % 256),
            seconds);
        ++numPictures;
    }

    void addPictures(double from, double to)
    {
        auto first = (int) std::lround(from * spec.video.fps);
        auto last = (int) std::lround(to * spec.video.fps);

        for (auto index = first; index < last; ++index)
            addPicture((double) index / spec.video.fps);
    }

    void addAudio(double from, double to)
    {
        auto tone = Tone {(int) std::lround((to - from) * sampleRate)};
        encoder->appendAudio(tone.buffer(), from);
    }

    void finish()
    {
        encoder->finish().waitFor(generousTimeout);
        check(load());
    }

    double audioSeconds() const
    {
        return demuxer.audioTrack().seconds()
               - (double) readBE(boxAt(track(1), {"edts", "elst"}).last(8), 0, 4)
                     / sampleRate;
    }

    Video::EncoderSpec spec;
    OwningPointer<Video::Encoder> encoder = Video::makeEncoder();
    int numPictures = 0;
};

std::string failureOf(Threads::Async<void> finished)
{
    try
    {
        finished.waitFor(generousTimeout);
    }
    catch (const Threads::AsyncError& error)
    {
        return error.what();
    }

    return {};
}

auto tVideoOnly = encoderTest("Encoder/videoAloneKeepsItsTimes") = []
{
    auto recording = Recording {specFor(161, 121, 20, false)};
    auto offsets = Vector<double> {0.0, 0.05, 0.2, 0.21, 0.9};

    check(!recording.encoder->acceptsAudio());

    for (auto offset: offsets)
        recording.addPicture(5.0 + offset);

    recording.finish();

    auto& demuxer = recording.demuxer;
    check(demuxer.track().width == 160);
    check(demuxer.track().height == 120);
    check(!demuxer.audioTrack().present);

    auto times = sampleTimesOf(recording, 0);
    check(times.size() == offsets.size());

    for (auto index = 0; index < std::min(times.size(), offsets.size()); ++index)
        check(Maths::nearlyEqual(times[index], offsets[index], 1e-4));
};

auto tInterleaves = encoderTest("Encoder/soundAndPictureAreInterleaved") = []
{
    auto recording = Recording {specFor(160, 120, 20, true)};

    for (auto half = 0; half < 6; ++half)
    {
        auto from = half * 0.5;
        recording.addAudio(from, from + 0.5);
        recording.addPictures(from, from + 0.5);
    }

    recording.finish();

    check(samplesOf(recording, 0).size() == 60);
    check(Maths::nearlyEqual(recording.audioSeconds(), 3.0, 0.001));
    check(worstInterleaving(recording) < 0.05,
          Strings::format("{} s apart", worstInterleaving(recording)));
};

auto tLateSound = encoderTest("Encoder/lateSoundStaysInSync") = []
{
    auto recording = Recording {specFor(160, 120, 20, true)};

    recording.addPictures(1.0, 1.5);
    recording.addAudio(1.25, 2.0);
    recording.addPictures(1.5, 2.0);
    recording.finish();

    constexpr auto priming = 1600.0 / sampleRate;
    check(Maths::nearlyEqual(sampleTimesOf(recording, 0)[0], 0.0, 1e-3));
    check(Maths::nearlyEqual(sampleTimesOf(recording, 1)[0] + priming, 0.25, 2e-3));
    check(Maths::nearlyEqual(recording.audioSeconds(), 0.75, 1e-3));
};

auto tLatePicture = encoderTest("Encoder/latePictureStaysInSync") = []
{
    auto recording = Recording {specFor(160, 120, 20, true)};

    recording.addAudio(0.0, 0.8);
    recording.addPictures(0.3, 1.0);
    recording.finish();

    check(Maths::nearlyEqual(sampleTimesOf(recording, 0)[0], 0.3, 2e-3));
    check(samplesOf(recording, 0).size() == recording.numPictures);
};

auto tGaps = encoderTest("Encoder/soundAfterAGapKeepsItsTime") = []
{
    auto log = LogCapture {};
    auto recording = Recording {specFor(160, 120, 20, true)};

    recording.addPictures(0.0, 0.5);
    recording.addAudio(0.0, 0.5);
    recording.addAudio(0.504, 0.7);
    recording.addAudio(1.5, 2.0);
    check(!log.saw("audio frames dropped"));

    recording.addAudio(1.9, 2.2);
    recording.finish();

    check(Maths::nearlyEqual(recording.audioSeconds(), 2.2, 0.001),
          Strings::format("{} s", recording.audioSeconds()));
    check(log.saw("4800 audio frames dropped"));
};

auto tUnevenEnds = encoderTest("Encoder/eitherTrackMayEndEarly") = []
{
    auto shortPicture = Recording {specFor(160, 120, 20, true)};
    shortPicture.addPictures(0.0, 0.25);

    for (auto second = 0; second < 8; ++second)
        shortPicture.addAudio(second, second + 1);

    shortPicture.finish();
    check(samplesOf(shortPicture, 0).size() == 5);
    check(Maths::nearlyEqual(shortPicture.audioSeconds(), 8.0, 0.001));

    auto shortSound = Recording {specFor(160, 120, 20, true)};
    shortSound.addAudio(0.0, 0.25);
    shortSound.addPictures(0.0, 4.0);
    shortSound.finish();
    check(samplesOf(shortSound, 0).size() == 80);
    check(Maths::nearlyEqual(shortSound.audioSeconds(), 0.25, 0.001));
};

auto tTwoThreads = encoderTest("Encoder/takesSoundAndPicturesFromTwoThreads") = []
{
    auto recording = Recording {specFor(320, 240, 30, true)};

    auto soundThread = Threads::Thread {
        [&]
        {
            for (auto block = 0; block < 400; ++block)
                recording.addAudio(block * 0.01, (block + 1) * 0.01);
        }};

    recording.addPictures(0.0, 4.0);
    soundThread.join();
    recording.finish();

    check(samplesOf(recording, 0).size() == 120);
    check(Maths::nearlyEqual(recording.audioSeconds(), 4.0, 0.001));
};

auto tBusy = encoderTest("Encoder/picturesDroppedWhileBusyAreLogged") = []
{
    constexpr auto numOffered = 40;

    auto log = LogCapture {};
    auto recording = Recording {specFor(1280, 720, 60, false)};
    auto image = noiseImage(1280, 720, 1);

    for (auto index = 0; index < numOffered; ++index)
        recording.encoder->appendImage(image, index / 60.0);

    recording.finish();

    auto numDropped = numOffered - recording.demuxer.samples().size();
    check(numDropped > 0);
    check(log.saw(Strings::format("{} pictures dropped", numDropped)));
};

auto tRepeatedTime = encoderTest("Encoder/pictureThatIsNotLaterIsDropped") = []
{
    auto log = LogCapture {};
    auto recording = Recording {specFor(160, 120, 20, false)};

    for (auto seconds: {0.0, 0.1, 0.1, 0.05, 0.2})
        recording.addPicture(seconds);

    recording.finish();
    check(recording.demuxer.samples().size() == 3);
    check(log.saw("2 pictures dropped"));
};

auto tMissingLibrary = test("Encoder/missingLibraryLeavesTheOldFile") = []
{
    auto path = ScopedEnv {Video::openH264PathVariable, missingLibrary};
    auto log = LogCapture {};
    auto file = TemporaryFile {".mp4"};
    auto encoder = Video::makeEncoder();
    Files::writeFile(file.path(), "an older recording");

    check(!encoder->begin(file.path(), specFor(64, 64, 10, true)));
    check(!encoder->acceptsAudio());
    check(log.saw(missingLibrary));

    encoder->waitUntilReady(generousTimeout);
    encoder->appendImage(flatImage(64, 64, 0), 0.0);
    encoder->appendAudio({}, 0.0);
    check(failureOf(encoder->finish()).empty());

    check(Files::readFile(file.path()) == "an older recording");
    check(!Video::writeSyntheticClip(file.path(), VideoTests::smallTestClip()));
};

auto tCannotEncodeWithoutLibrary =
    test("Encoder/canEncodeNothingWithoutAWorkingLibrary") = []
{
    for (auto* library: {missingLibrary, EACP_OPENH264_STUB_PATH})
    {
        auto path = ScopedEnv {Video::openH264PathVariable, library};
        check(!Video::canEncode(Video::VideoCodec::H264));
        check(!Video::canEncode(Video::VideoCodec::HevcWithAlpha));
    }
};

auto tRefusesAlpha = test("Encoder/refusesAlphaAndLeavesTheOldFile") = []
{
    check(!Video::canEncode(Video::VideoCodec::HevcWithAlpha));

    auto spec = specFor(64, 64, 10, true);
    spec.video.codec = Video::VideoCodec::HevcWithAlpha;

    for (auto* extension: {".mov", ".mp4"})
    {
        auto log = LogCapture {};
        auto file = TemporaryFile {extension};
        auto encoder = Video::makeEncoder();
        Files::writeFile(file.path(), "an older recording");

        check(!encoder->begin(file.path(), spec));
        check(!encoder->acceptsAudio());
        check(log.saw("cannot write HEVC with alpha"));
        check(failureOf(encoder->finish()).empty());
        check(Files::readFile(file.path()) == "an older recording");
    }
};

auto tWritesAfterRefusingAlpha =
    encoderTest("Encoder/writesH264AfterRefusingAlpha") = []
{
    auto file = TemporaryFile {".mov"};
    auto encoder = Video::makeEncoder();
    auto spec = specFor(64, 64, 10, false);

    spec.video.codec = Video::VideoCodec::HevcWithAlpha;
    check(!encoder->begin(file.path(), spec));

    spec.video.codec = Video::VideoCodec::H264;
    check(encoder->begin(file.path(), spec));
    encoder->appendImage(flatImage(64, 64, 128), 0.0);
    check(failureOf(encoder->finish()).empty());
    check(Video::Mp4Demuxer {}.open(file.path()));
};

auto tRecorderWithoutLibrary = test("Recorder/refusesToStartWithoutTheLibrary") = []
{
    auto path = ScopedEnv {Video::openH264PathVariable, missingLibrary};
    auto host = UI::ComponentHost {};
    host.setBounds({0.f, 0.f, 64.f, 64.f});

    auto file = TemporaryFile {".mp4"};
    auto recorder = Video::VideoRecorder {};

    check(!recorder.start(host, file.path(), {.scale = 1.f}));
    check(!recorder.isRecording());
    recorder.stop().waitFor(generousTimeout);
    check(!File {file.path()}.exists());
};

auto tUnwritablePath = encoderTest("Encoder/unwritablePathIsRefused") = []
{
    auto log = LogCapture {};
    auto file = TemporaryFile {};
    Files::writeFile(file.path(), "not a directory");

    auto encoder = Video::makeEncoder();
    check(!encoder->begin(file.path() / "clip.mp4", specFor(64, 64, 10, false)));
    check(log.saw("cannot write to"));
};

auto tWriteFailure = encoderTest("Encoder/writeFailureEndsTheRecording") = []
{
    auto log = LogCapture {};
    auto file = TemporaryFile {".mp4"};
    auto encoder = Video::makeEncoder();
    auto spec = specFor(640, 480, 30, true);
    spec.video.bitrate = 40'000'000;
    auto tone = Tone {sampleRate / 30};

    {
        auto limit = VideoTests::ScopedFileSizeLimit {128 * 1024};
        check(encoder->begin(file.path(), spec));

        for (auto index = 0; index < 60 && encoder->acceptsAudio(); ++index)
        {
            encoder->waitUntilReady(generousTimeout);
            encoder->appendImage(noiseImage(640, 480, index + 1), index / 30.0);
            encoder->appendAudio(tone.buffer(), index / 30.0);
        }

        check(!encoder->acceptsAudio());
        check(Strings::contains(failureOf(encoder->finish()), "cannot write"));
    }

    check(log.saw("the recording failed"));
    check(File {file.path()}.exists());
    check(!Video::Mp4Demuxer {}.open(file.path()));

    check(encoder->begin(file.path(), spec));
    encoder->appendImage(noiseImage(640, 480, 1), 0.0);
    check(failureOf(encoder->finish()).empty());
};

auto tNoPicture = encoderTest("Encoder/recordingWithoutPicturesFails") = []
{
    auto file = TemporaryFile {".mp4"};
    auto encoder = Video::makeEncoder();

    check(encoder->begin(file.path(), specFor(64, 64, 10, false)));
    check(Strings::contains(failureOf(encoder->finish()), "no picture"));
};

auto tAbandoned = encoderTest("Encoder/destructionAbandonsTheRecording") = []
{
    auto file = TemporaryFile {".mp4"};
    auto encoder = Video::makeEncoder();
    auto tone = Tone {sampleRate / 2};
    check(encoder->begin(file.path(), specFor(640, 480, 30, true)));

    for (auto index = 0; index < 8; ++index)
        encoder->appendImage(noiseImage(640, 480, index + 1), index / 30.0);

    encoder->appendAudio(tone.buffer(), 0.0);

    auto clock = Time::Stopwatch {};
    encoder = {};
    check(clock.elapsedMilliseconds() < 5000.0);

    check(File {file.path()}.exists());
    check(!Video::Mp4Demuxer {}.open(file.path()));
};

auto tDestroyedWhileFinishing =
    encoderTest("Encoder/destructionAfterFinishKeepsTheFile") = []
{
    auto recording = Recording {specFor(320, 240, 30, true)};
    recording.addPictures(0.0, 0.1);

    auto finished = recording.encoder->finish();
    recording.encoder = {};
    check(recording.load());
    check(recording.demuxer.samples().size() == 3);

    finished.waitFor(generousTimeout);
};
} // namespace EncoderTests
