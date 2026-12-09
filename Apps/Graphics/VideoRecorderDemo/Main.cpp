#include <eacp/Core/Utils/Environment.h>
#include <eacp/UI/UI.h>
#include <eacp/Video/VideoRecorder.h>

#include <Gallery/Demo.h>

#include <cmath>
#include <string>

namespace VideoRecorderDemoDemo
{
using namespace eacp;
using namespace Graphics;

namespace
{
// A stable path in the user's Downloads folder so the clip is easy to find; the
// recorder deletes any existing file there first, so only one ever accumulates.
FilePath outputPath()
{
    auto dir = FilePath::downloadsDirectory();
    if (dir.empty())
        dir = FilePath::tempDirectory();

    return dir / "eacp-recording.mp4";
}
} // namespace

// A dark panel with a red box sliding left-to-right, driven by a display link,
// so the recorded video shows visible motion.
//
// What the recorder captures is the component tree, and it needs to know nothing
// about that: a ComponentHost is a GPUView, and a GPUView renders its content
// off-screen for a snapshot the same way it renders it to the window. So the
// capture path is the GPU one rather than the layer one, which is what makes it
// exact rather than a re-run of paint().
struct Animated final : UI::Component
{
    void paint(UI::Graphics& g) override
    {
        auto area = getLocalBounds();

        g.fillAll({0.1f, 0.1f, 0.12f, 1.f});

        auto boxSize = 40.f;
        auto x = phase * (area.w - boxSize);

        g.setColour({0.95f, 0.3f, 0.2f, 1.f});
        g.fillRect({x, area.h / 2.f - boxSize / 2.f, boxSize, boxSize});
    }

    float phase = 0.f; // 0..1
};

struct Host final : UI::ComponentHost
{
    Host()
    {
        setBackgroundColour({0.1f, 0.1f, 0.12f, 1.f});
        setRootComponent(animated);
    }

    Animated animated;
};

struct App
{
    void tick(Threads::FrameTime time)
    {
        host.animated.phase = (float) (std::fmod(time.time, 2.0) / 2.0);
        host.animated.repaint();

        if (!started && time.time > 0.3)
        {
            path = outputPath().str();

            auto recordingOptions = Video::RecordingOptions {};
            auto screen = getEnvValue("EACP_CAPTURE") == "screen";
            recordingOptions.mode =
                screen ? Video::CaptureMode::Screen : Video::CaptureMode::Snapshot;

            started = recorder.start(host, path, recordingOptions);
            startTime = time.time;

            LOG(std::string(screen ? "screen" : "snapshot") + " capture -> " + path);
            if (!started)
                LOG("recording start FAILED");
        }

        if (started && !stopping && (time.time - startTime) >= 2.0)
        {
            stopping = true;
            recorder.stop().then(
                [this]
                {
                    LOG("recording finished: " + path);
                    Apps::quit();
                });
        }
    }

    Host host;
    Video::VideoRecorder recorder;

    WindowOptions options = []
    {
        auto o = WindowOptions();
        o.width = 240;
        o.height = 160;
        return o;
    }();
    Window window {host, options};

    bool started = false;
    bool stopping = false;
    double startTime = 0.0;
    std::string path;

    Threads::DisplayLink link {[this](Threads::FrameTime time) { tick(time); }};
};
} // namespace VideoRecorderDemoDemo

EACP_DEMO(VideoRecorderDemo)
{
    return eacp::Apps::run<App>();
}
