#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>
#include <Gallery/Recording.h>
#include <Gallery/SlidingBox.h>

#include <cmath>

namespace VideoRecorderDemoDemo
{
using namespace eacp;
using namespace Graphics;

namespace
{
Gallery::TimedRecordingOptions recordingOptions()
{
    auto options = Gallery::TimedRecordingOptions {};
    options.recording.mode = Gallery::captureModeFromEnvironment();
    return options;
}
} // namespace

// A dark panel with a red box sliding left-to-right, driven by a display link,
// so the recorded video shows visible motion, saved to Downloads.
//
// What the recorder captures is the component tree, and it needs to know nothing
// about that: a ComponentHost is a GPUView, and a GPUView renders its content
// off-screen for a snapshot the same way it renders it to the window. So the
// capture path is the GPU one rather than the layer one, which is what makes it
// exact rather than a re-run of paint().
struct Host final : UI::ComponentHost
{
    Host()
    {
        setBackgroundColour({0.1f, 0.1f, 0.12f, 1.f});
        setRootComponent(box);
    }

    Gallery::SlidingBox box;
};

struct App
{
    void tick(Threads::FrameTime time)
    {
        host.box.phase = std::fmod(time.time, 2.0) / 2.0;
        host.box.repaint();
        recording.tick(time.time);
    }

    Host host;
    Gallery::TimedRecording recording {host, recordingOptions()};

    WindowOptions options = []
    {
        auto o = WindowOptions();
        o.width = 240;
        o.height = 160;
        return o;
    }();
    Window window {host, options};

    Threads::DisplayLink link {[this](Threads::FrameTime time) { tick(time); }};
};
} // namespace VideoRecorderDemoDemo

EACP_DEMO(VideoRecorderDemo)
{
    return eacp::Apps::run<App>();
}
