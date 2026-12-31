#include "Common.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/UI/UI.h>
#include <eacp/Video/Demux/Mp4Demuxer.h>
#include <eacp/Video/VideoRecorder.h>

#include <algorithm>

using namespace nano;
using namespace eacp;
using namespace VideoTests;

namespace RecorderTests
{
namespace
{
constexpr auto hostWidth = 128;
constexpr auto hostHeight = 96;
constexpr auto recordFps = 20;
constexpr auto recordSeconds = 0.6;

// The most one turn of the event loop adds to a take. A loaded CI VM can hold
// the main thread for over a second, during which nothing is captured and no
// audio is pushed, so a stall extends the take instead of using it up.
constexpr auto longestTurnSeconds = 0.05;

// Sampled away from every edge, where 4:2:0 chroma would blend two colours.
struct Sample
{
    int x = 0;
    int y = 0;
    Graphics::Color expected;
};

const Sample sceneSamples[] = {{32, 24, Graphics::Color::red()},
                               {32, 72, Graphics::Color::green()},
                               {96, 48, Graphics::Color::blue()}};

struct PaintedHalf final : UI::Component
{
    void paint(UI::Graphics& g) override
    {
        auto area = getLocalBounds();
        auto half = area.h / 2.f;

        g.setColour(Graphics::Color::red());
        g.fillRect({0.f, 0.f, area.w, half});
        g.setColour(Graphics::Color::green());
        g.fillRect({0.f, half, area.w, half});
    }
};

struct BlueGPU final : UI::GPUComponent
{
    void render(GPU::Frame& frame) override
    {
        frame.beginPass({Graphics::Color::blue()});
    }
};

struct Scene final : UI::Component
{
    Scene()
    {
        addAndMakeVisible(painted);
        addAndMakeVisible(gpu);
    }

    void resized() override
    {
        auto area = getLocalBounds();
        auto half = area.w / 2.f;

        painted.setBounds({0.f, 0.f, half, area.h});
        gpu.setBounds({half, 0.f, half, area.h});
    }

    PaintedHalf painted;
    BlueGPU gpu;
};

struct SceneHost final : UI::ComponentHost
{
    SceneHost()
    {
        setBackgroundColour(Graphics::Color::black());
        setBounds({0.f, 0.f, (float) hostWidth, (float) hostHeight});
        resized();
        setRootComponent(scene);
    }

    Scene scene;
};

// Silence, pushed in step with the clock the way an audio device would.
struct SilentAudio
{
    explicit SilentAudio(const Video::AudioSpec& specToUse)
        : spec(specToUse)
    {
        samples.resize(blockFrames);
        channels.assign(spec.numChannels, samples.data());
    }

    void pushUpTo(Video::VideoRecorder& recorder, double seconds)
    {
        while (pushedFrames + blockFrames <= seconds * spec.sampleRate)
        {
            recorder.pushAudio({channels.data(), spec.numChannels, blockFrames});
            pushedFrames += blockFrames;
        }
    }

    double pushedSeconds() const { return (double) pushedFrames / spec.sampleRate; }

    static constexpr auto blockFrames = 480;

    Video::AudioSpec spec;
    Vector<float> samples;
    Vector<const float*> channels;
    std::int64_t pushedFrames = 0;
};

Video::RecordingOptions optionsFor(Video::CaptureMode mode)
{
    auto options = Video::RecordingOptions {};
    options.mode = mode;
    options.scale = 1.f;
    options.fps = recordFps;
    return options;
}

struct Take
{
    bool started = false;
    double seconds = 0.0;
    double audioSeconds = 0.0;
};

// Records the host for recordSeconds of event-loop turns, driven by the
// recorder's own display link while the event loop runs, then waits for the
// file to close.
Take record(UI::ComponentHost& host,
            const FilePath& path,
            const Video::RecordingOptions& options)
{
    auto recorder = Video::VideoRecorder {};
    auto take = Take {};

    take.started = recorder.start(host, path, options);
    if (!take.started)
        return take;

    auto audio = SilentAudio {options.audio.value_or(Video::AudioSpec {})};
    auto clock = Time::Stopwatch {};
    auto elapsed = [&] { return clock.elapsedMilliseconds() / 1000.0; };
    auto recorded = 0.0;
    auto turnStart = 0.0;

    while (recorded < recordSeconds)
    {
        Threads::runEventLoopFor(Time::MS {5});

        auto now = elapsed();
        recorded += std::min(now - turnStart, longestTurnSeconds);
        turnStart = now;

        if (options.audio)
            audio.pushUpTo(recorder, recorded);
    }

    take.seconds = elapsed();
    take.audioSeconds = audio.pushedSeconds();
    recorder.stop().waitFor(Time::MS {10'000});

    return take;
}

bool showsTheScene(const Graphics::Image& image)
{
    if (image.width() != hostWidth || image.height() != hostHeight)
        return false;

    for (const auto& sample: sceneSamples)
        if (!colorsMatch(image.at(sample.x, sample.y), sample.expected))
            return false;

    return true;
}

bool isBlackFrame(const Graphics::Image& image)
{
    for (const auto& sample: sceneSamples)
        if (!isNearColor(
                image.at(sample.x, sample.y), Graphics::Color::black(), 0.1f))
            return false;

    return true;
}

// Audio pushed before the first picture opens the file's timeline, and the
// decoder fills the gap up to that picture with black.
int leadInFrames(const DecodedClip& clip)
{
    auto count = 0;

    while (count + 1 < (int) clip.frames.size() && isBlackFrame(clip.frames[count]))
        ++count;

    return count;
}

// A loaded runner captures well under the rate, so only the ceiling is held to
// it.
void checkRecordedScene(const FilePath& path, const Take& take)
{
    auto clip = decodeClip(path);
    check(clip.opened);

    auto expectedFrames = take.seconds * recordFps;
    auto firstPicture = take.audioSeconds > 0.0 ? leadInFrames(clip) : 0;
    auto frames = (int) clip.frames.size() - firstPicture;
    auto longestDuration = take.seconds + 1.0 / recordFps + 0.1;

    auto timing = Strings::format(
        "{} frames over {}s, recorded {}s, first at {}s, last at {}s",
        frames,
        clip.info.duration,
        take.seconds,
        clip.times.empty() ? -1.0 : clip.times.front(),
        clip.times.empty() ? -1.0 : clip.times.back());

    check(clip.info.width == hostWidth);
    check(clip.info.height == hostHeight);
    check(frames >= 3, timing);
    check(frames <= expectedFrames + 2, timing);
    check(clip.info.duration > 0.0, timing);
    check(clip.info.duration <= longestDuration, timing);

    for (auto index = firstPicture; index < (int) clip.frames.size(); ++index)
        check(showsTheScene(clip.frames[index]),
              Strings::format(
                  "frame {} of {}: {}", index, clip.frames.size(), timing));
}

bool hasDevice()
{
    return GPU::Device::shared().isValid();
}

void recordsTheScene(Video::CaptureMode mode)
{
    if (!hasDevice())
        return;

    auto host = SceneHost {};
    auto file = TemporaryFile {".mp4"};

    auto take = record(host, file.path(), optionsFor(mode));
    check(take.started);

    if (take.started)
        checkRecordedScene(file.path(), take);
}

void recordsPushedAudio(Video::CaptureMode mode)
{
    if (!hasDevice())
        return;

    auto host = SceneHost {};
    auto file = TemporaryFile {".mp4"};
    auto options = optionsFor(mode);
    options.audio = Video::AudioSpec {};

    auto take = record(host, file.path(), options);
    check(take.started);

    if (!take.started)
        return;

    checkRecordedScene(file.path(), take);

    auto demuxer = Video::Mp4Demuxer {};
    check(demuxer.open(file.path()));

    auto& track = demuxer.audioTrack();
    check(track.present);
    check(track.numChannels == options.audio->numChannels);
    check(track.sampleRate == options.audio->sampleRate);
    check(Maths::nearlyEqual(track.seconds(), take.audioSeconds, 0.15),
          Strings::format(
              "audio track {}s, pushed {}s", track.seconds(), take.audioSeconds));
}
} // namespace

auto tSnapshotRecordsTheHost =
    encoderTest("Recorder/snapshotRecordsPaintAndGPUContent") = []
{ recordsTheScene(Video::CaptureMode::Snapshot); };

auto tSnapshotRecordsAudio = encoderTest("Recorder/snapshotRecordsPushedAudio") = []
{ recordsPushedAudio(Video::CaptureMode::Snapshot); };

// GpuDirect renders into an IOSurface-backed buffer, which only the Apple
// encoder offers; elsewhere start() turns the tier down.
auto tGpuDirectRecordsTheHost =
    codecTest("Recorder/gpuDirectRecordsPaintAndGPUContent") = []
{
    if constexpr (Platform::isApple())
        recordsTheScene(Video::CaptureMode::GpuDirect);
};

auto tGpuDirectRecordsAudio = codecTest("Recorder/gpuDirectRecordsPushedAudio") = []
{
    if constexpr (Platform::isApple())
        recordsPushedAudio(Video::CaptureMode::GpuDirect);
};
} // namespace RecorderTests
