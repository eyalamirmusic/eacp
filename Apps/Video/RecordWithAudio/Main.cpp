// Recording a view and an audio track into one file. eacp has no audio source
// of its own -- the app owns the sound -- so the recorder takes blocks pushed
// in from whatever thread produces them, here a stand-in device thread.
//
// The clip is also built to be measured. The box is against a wall on every
// whole second and a blip sounds at exactly that moment, so the gap between the
// two in the finished file is the capture path's latency, in a form a frame
// step or an audio editor reads straight off. What it will NOT show is drift:
// the two media are stamped on one clock, so the gap stays put -- ~40 ms for
// the snapshot tier, more for a screen-captured window, whose pixels are as old
// as the compositor's copy of them. Feed that number back as
// AudioSpec::latencyFrames and the file lines up.
//
// EACP_CAPTURE=screen switches tiers.

#include <eacp/Core/Maths/Maths.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/UI/UI.h>
#include <eacp/Video/VideoRecorder.h>

#include <atomic>
#include <cmath>

#include <Gallery/Demo.h>
#include <Gallery/Recording.h>
#include <Gallery/SlidingBox.h>

namespace RecordWithAudioDemo
{
using namespace eacp;
using namespace Graphics;

namespace
{
// The box crosses the window and comes back every two seconds, so it is against
// a wall on every whole second -- which is where the blip below lands. Picture
// and sound each read the time and work out their own state from it, never from
// each other, so a file whose blip does not fall on the frame the box turns is
// out of sync, and by how much is countable in frames.
constexpr auto bouncePeriod = 2.0;

// The one origin both sides measure from. The display link's own clock starts
// at its first tick, which is a window creation later than the tone thread
// starts, so neither side may use a zero of its own.
class Clock
{
public:
    double elapsed() const { return stopwatch.elapsedMilliseconds() / 1000.0; }

private:
    Time::Stopwatch stopwatch;
};

double bouncePhase(double seconds)
{
    auto phase = std::fmod(seconds, bouncePeriod) / (bouncePeriod / 2.0);
    return phase < 1.0 ? phase : 2.0 - phase;
}

float blipSample(double seconds)
{
    auto sinceBlip = std::fmod(seconds, bouncePeriod / 2.0);
    auto envelope = std::exp(-sinceBlip * 25.0);

    return (float) (0.3 * envelope * std::sin(Maths::twoPi * 880.0 * sinceBlip));
}

bool wantsScreenTier()
{
    return Gallery::captureModeFromEnvironment() == Video::CaptureMode::Screen;
}

Gallery::TimedRecordingOptions recordingOptions(const Video::AudioSpec& audio)
{
    auto options = Gallery::TimedRecordingOptions {};
    options.fileName = "eacp-recording-with-audio.mp4";
    options.recording.mode = Gallery::captureModeFromEnvironment();
    options.recording.audio = audio;
    options.startAfter = 0.5;
    options.length = 4.0;
    return options;
}

// Stands in for an audio device: a thread producing exactly as many frames as
// real time has called for, in blocks, on its own clock -- which is the shape
// pushAudio is written for. A plugin or a host engine pushes from its callback
// instead; nothing else changes.
class ToneDevice
{
public:
    ToneDevice(Video::VideoRecorder& recorderToUse,
               const Video::AudioSpec& specToUse,
               const Clock& clockToUse)
        : recorder(recorderToUse)
        , spec(specToUse)
        , clock(clockToUse)
    {
        samples.resize(spec.numChannels * blockFrames);
        channels.resize(spec.numChannels);

        for (auto channel = 0; channel < spec.numChannels; ++channel)
            channels[channel] = samples.data() + channel * blockFrames;
    }

    ~ToneDevice() { stop(); }

    void start()
    {
        running = true;
        thread.start([this] { run(); });
    }

    void stop()
    {
        running = false;
        thread.join();
    }

private:
    void run()
    {
        auto produced = std::int64_t {0};

        while (running)
        {
            auto due = (std::int64_t) (clock.elapsed() * spec.sampleRate);

            if (due - produced < blockFrames)
            {
                Time::sleepMS(2);
                continue;
            }

            for (auto frame = 0; frame < blockFrames; ++frame)
            {
                auto value =
                    blipSample((double) (produced + frame) / spec.sampleRate);

                for (auto channel = 0; channel < spec.numChannels; ++channel)
                    samples[channel * blockFrames + frame] = value;
            }

            recorder.pushAudio({channels.data(), spec.numChannels, blockFrames});
            produced += blockFrames;
        }
    }

    static constexpr auto blockFrames = 256;

    Video::VideoRecorder& recorder;
    Video::AudioSpec spec;
    const Clock& clock;
    Vector<float> samples;
    Vector<const float*> channels;
    std::atomic<bool> running {false};
    Threads::Thread thread {{.name = "Tone Device"}};
};

struct Host final : UI::ComponentHost
{
    Host()
    {
        setBackgroundColour({0.1f, 0.1f, 0.12f, 1.f});
        setRootComponent(bouncing);
    }

    Gallery::SlidingBox bouncing;
};
} // namespace

struct App
{
    App()
    {
        // The animation is what the recording is measured against, so it is
        // paced to the rate being captured rather than to the panel: repainting
        // at 120 Hz into a 60 Hz capture leaves the compositor a frame behind
        // and the file reads as if the sound were early.
        link.setMaxFps(60);

        // Asked for up front, because the answer only reaches the next launch:
        // the grant a first-time user gives here applies to the run after this
        // one, so the recording below still fails and says why.
        if (wantsScreenTier() && !Video::hasScreenCapturePermission())
            Video::requestScreenCapturePermission(
                [](bool granted)
                {
                    LOG(granted ? "screen recording permitted"
                                : "screen recording not permitted -- grant it in "
                                  "System Settings and relaunch");
                });

        recording.onFinished = [this]
        {
            LOG("dropped ",
                recording.recorder.droppedAudioFrames(),
                " audio frames");
        };

        device.start();
    }

    void tick()
    {
        auto now = clock.elapsed();

        host.bouncing.phase = bouncePhase(now);
        host.bouncing.repaint();
        recording.tick(now);
    }

    Host host;
    Clock clock;
    Video::AudioSpec audio;
    Gallery::TimedRecording recording {host, recordingOptions(audio)};
    ToneDevice device {recording.recorder, audio, clock};

    WindowOptions options = []
    {
        auto o = WindowOptions();
        o.width = 320;
        o.height = 200;
        return o;
    }();
    Window window {host, options};

    Threads::DisplayLink link {[this] { tick(); }};
};
} // namespace RecordWithAudioDemo

EACP_DEMO(RecordWithAudio)
{
    return eacp::Apps::run<App>();
}
