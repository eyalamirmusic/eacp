#include "Common.h"

#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Core/Utils/Time.h>

#include <volk.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

// Without a display server these skip, which ctest scores as a pass, so
// EACP_REQUIRE_DISPLAY=1 turns the skip into a failure.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace
{
bool waylandIsNamed()
{
    return !getEnvValue("WAYLAND_DISPLAY").empty()
           || !getEnvValue("WAYLAND_SOCKET").empty();
}

bool x11IsNamed()
{
    return !getEnvValue("DISPLAY").empty();
}

// Not a connection attempt - making one is the window backend's job. The rule
// mirrors linuxChooseWindowSystem: eacp-gpu links no window system, so the
// test reads the same environment the backend does rather than asking it.
bool displayIsReachable()
{
    if (Apps::getAppEnvironment().headless)
        return false;

    auto requested = Strings::toLower(getEnvValue("EACP_WINDOW_SYSTEM"));

    if (requested == "x11")
        return x11IsNamed();

    if (requested == "wayland")
        return waylandIsNamed();

    return waylandIsNamed() || x11IsNamed();
}

bool noDisplay()
{
    if (displayIsReachable())
        return false;

    check(!getEnvFlag("EACP_REQUIRE_DISPLAY"),
          "EACP_REQUIRE_DISPLAY=1 but no display server was reachable - "
          "every case in this file would otherwise have skipped and reported "
          "a pass");

    return true;
}

bool noDeviceOrDisplay()
{
    return !Device::shared().isValid() || noDisplay();
}

struct CountingView final : GPUView
{
    // Protected on GPUView; a test is that subclass.
    using GPUView::renderNow;

    void render(Frame& frame) override
    {
        ++renders;
        everyFrameWasValid = everyFrameWasValid && frame.isValid();

        auto pass = frame.beginPass({});

        lastWidth = pass.targetWidth();
        lastHeight = pass.targetHeight();
        lastFrameScale = frame.backingScale();
    }

    void update(Threads::FrameTime time) override
    {
        ++updates;
        lastTime = time;
    }

    int renders = 0;
    int updates = 0;
    bool everyFrameWasValid = true;
    int lastWidth = 0;
    int lastHeight = 0;
    float lastFrameScale = 0.f;
    Threads::FrameTime lastTime;
};

// Dozens of chances at 60 Hz, but seconds when nothing is ever presented.
constexpr auto presentTimeout = Time::MS {3000};

// Within a pixel: ViewSurface rounds bounds times scale to whole pixels
// without saying which way.
bool matchesPixels(int reported, float points, float scale)
{
    const auto expected = static_cast<int>(std::lround(points * scale));

    return reported >= expected - 1 && reported <= expected + 1;
}

Graphics::WindowOptions windowSized(int width, int height)
{
    return {.title = "eacp present tests", .width = width, .height = height};
}

void showWith(Graphics::Window& window, Graphics::View& view)
{
    window.setContentView(view);
    window.setVisible(true);
}

// An X11 window handle is an id an EmbeddedView can be a child of; a Wayland
// one is a wl_surface and nothing may be embedded in it.
bool embeddingIsPossible()
{
    return getEnvValue("EACP_WINDOW_SYSTEM") == "x11";
}

// Swaps volk's process-wide vkAcquireNextImageKHR for one that answers its
// first call with VK_TIMEOUT; main thread only, restored on destruction.
struct AcquireTimingOutOnce
{
    AcquireTimingOutOnce()
    {
        attempts = 0;
        real = vkAcquireNextImageKHR;
        vkAcquireNextImageKHR = acquire;
    }

    ~AcquireTimingOutOnce() { vkAcquireNextImageKHR = real; }

    AcquireTimingOutOnce(const AcquireTimingOutOnce&) = delete;
    AcquireTimingOutOnce& operator=(const AcquireTimingOutOnce&) = delete;

    static VKAPI_ATTR VkResult VKAPI_CALL acquire(VkDevice device,
                                                  VkSwapchainKHR swapchain,
                                                  std::uint64_t timeout,
                                                  VkSemaphore semaphore,
                                                  VkFence fence,
                                                  std::uint32_t* index)
    {
        if (++attempts == 1)
            return VK_TIMEOUT;

        return real(device, swapchain, timeout, semaphore, fence, index);
    }

    static inline PFN_vkAcquireNextImageKHR real = nullptr;
    static inline int attempts = 0;
};

struct AcquireResultCount
{
    VkResult result;
    const char* name;
    int count = 0;
};

// Wraps volk's process-wide vkAcquireNextImageKHR to time every real call;
// main thread only, restored on destruction.
struct AcquireTimings
{
    AcquireTimings()
    {
        durations = {};
        stalls = 0;
        resultCounts = {{
            {VK_SUCCESS, "VK_SUCCESS"},
            {VK_SUBOPTIMAL_KHR, "VK_SUBOPTIMAL_KHR"},
            {VK_TIMEOUT, "VK_TIMEOUT"},
            {VK_NOT_READY, "VK_NOT_READY"},
            {VK_ERROR_OUT_OF_DATE_KHR, "VK_ERROR_OUT_OF_DATE_KHR"},
            {VK_RESULT_MAX_ENUM, "other"},
        }};

        real = vkAcquireNextImageKHR;
        vkAcquireNextImageKHR = acquire;
    }

    ~AcquireTimings() { vkAcquireNextImageKHR = real; }

    AcquireTimings(const AcquireTimings&) = delete;
    AcquireTimings& operator=(const AcquireTimings&) = delete;

    static constexpr auto stallMilliseconds = 50.0;

    static VKAPI_ATTR VkResult VKAPI_CALL acquire(VkDevice device,
                                                  VkSwapchainKHR swapchain,
                                                  std::uint64_t timeout,
                                                  VkSemaphore semaphore,
                                                  VkFence fence,
                                                  std::uint32_t* index)
    {
        auto stopwatch = Time::Stopwatch {};
        const auto result =
            real(device, swapchain, timeout, semaphore, fence, index);
        const auto milliseconds = stopwatch.elapsedMilliseconds();

        durations.add(milliseconds);
        countResult(result);

        if (milliseconds > stallMilliseconds || result == VK_TIMEOUT
            || result == VK_NOT_READY)
            ++stalls;

        return result;
    }

    static void countResult(VkResult result)
    {
        for (auto& entry: resultCounts)
        {
            if (entry.result == result || entry.result == VK_RESULT_MAX_ENUM)
            {
                ++entry.count;
                return;
            }
        }
    }

    // "VK_SUCCESS x180, VK_TIMEOUT x1"
    static std::string describeResults()
    {
        auto text = std::string {};

        for (const auto& entry: resultCounts)
        {
            if (entry.count == 0)
                continue;

            if (!text.empty())
                text += ", ";

            text += Strings::format("{} x{}", entry.name, entry.count);
        }

        return text.empty() ? "none" : text;
    }

    static std::string summary()
    {
        return Strings::format(
            "{} acquires, {} stalled (>{} ms, VK_TIMEOUT or VK_NOT_READY), "
            "max {:.2f} ms, p99 {:.2f} ms, results: {}",
            durations.size(),
            stalls,
            stallMilliseconds,
            durations.maximum(),
            durations.percentile(0.99),
            describeResults());
    }

    static inline PFN_vkAcquireNextImageKHR real = nullptr;
    static inline Time::Samples durations;
    static inline int stalls = 0;
    static inline std::array<AcquireResultCount, 6> resultCounts;
};

double acquireStallSeconds()
{
    constexpr auto defaultSeconds = 3.0;
    const auto seconds =
        Strings::parseOr(getEnvValue("EACP_ACQUIRE_STALL_SECONDS"), defaultSeconds);

    return seconds > 0.0 ? seconds : defaultSeconds;
}
} // namespace

auto tWindowPresentsAFrame = test("Present/aShownWindowPresentsAFrame") = []
{
    if (noDeviceOrDisplay())
        return;

    auto view = CountingView {};
    auto window = Graphics::Window {windowSized(320, 240)};
    showWith(window, view);

    const auto drew =
        Threads::runEventLoopUntil([&] { return view.renders > 0; }, presentTimeout);

    check(drew, "no frame was presented within the timeout");
    check(view.everyFrameWasValid, "a drawable Frame reported itself invalid");
    check(view.lastWidth > 0);
    check(view.lastHeight > 0);
};

auto tContinuousKeepsGoing = test("Present/continuousModeKeepsPresenting") = []
{
    if (noDeviceOrDisplay())
        return;

    auto view = CountingView {};
    auto window = Graphics::Window {windowSized(320, 240)};
    showWith(window, view);

    view.setContinuous(true);

    const auto ran = Threads::runEventLoopUntil([&] { return view.renders >= 3; },
                                                presentTimeout);

    check(ran, "continuous mode stopped after fewer than three frames");

    // update() runs before the render it belongs to.
    check(view.updates >= view.renders - 1);

    view.setContinuous(false);

    const auto after = view.renders;
    Threads::runEventLoopFor(Time::MS {200});

    check(view.renders == after, "frames kept coming after setContinuous(false)");
};

// The cap divides the compositor's frame callbacks, and a tick that skips has
// to ask for the next callback itself: nothing else commits for it, and the
// loop would stop at the first skip.
auto tMaxFpsPacesContinuousMode = test("Present/maxFpsPacesContinuousMode") = []
{
    if (noDeviceOrDisplay())
        return;

    auto view = CountingView {};
    auto window = Graphics::Window {windowSized(320, 240)};
    showWith(window, view);

    view.setMaxFps(10);
    view.setContinuous(true);

    check(
        Threads::runEventLoopUntil([&] { return view.renders > 0; }, presentTimeout),
        "a capped continuous view never presented");

    const auto before = view.renders;

    Threads::runEventLoopFor(Time::MS {1500});

    const auto drawn = view.renders - before;

    view.setContinuous(false);

    // Fifteen is the figure; the bounds are wide enough for a compositor that
    // pauses and a machine that is busy, and narrow enough that an uncapped
    // 60 Hz (ninety) or a loop that stopped (zero) fails.
    check(drawn >= 6, "a 10 fps view presented fewer than 6 frames in 1.5s");
    check(drawn <= 30, "a 10 fps view presented more than 30 frames in 1.5s");
};

auto tOnDemandFrames = test("Present/renderNowAndRepaintEachPresentOneFrame") = []
{
    if (noDeviceOrDisplay())
        return;

    auto view = CountingView {};
    auto window = Graphics::Window {windowSized(320, 240)};
    showWith(window, view);

    check(
        Threads::runEventLoopUntil([&] { return view.renders > 0; }, presentTimeout),
        "no frame was presented within the timeout");

    const auto afterFirst = view.renders;

    view.renderNow();
    check(view.renders == afterFirst + 1, "renderNow() did not render exactly once");

    const auto afterRenderNow = view.renders;

    view.repaint();
    check(Threads::runEventLoopUntil([&] { return view.renders > afterRenderNow; },
                                     presentTimeout),
          "repaint() never reached the view");

    check(view.renders == afterRenderNow + 1,
          "repaint() rendered more than one frame");
};

// A timed-out acquire leaves nothing on screen and nothing else will ask again,
// so the view has to retry the repaint itself.
auto tRepaintSurvivesAcquireTimeout =
    test("Present/aRepaintRetriesAfterAnAcquireTimeout") = []
{
    if (noDeviceOrDisplay())
        return;

    auto view = CountingView {};
    auto window = Graphics::Window {windowSized(320, 240)};
    showWith(window, view);

    check(
        Threads::runEventLoopUntil([&] { return view.renders > 0; }, presentTimeout),
        "no frame was presented within the timeout");

    const auto afterFirst = view.renders;
    view.repaint();
    check(Threads::runEventLoopUntil([&] { return view.renders > afterFirst; },
                                     presentTimeout),
          "repaint() never reached the view");
    check(vkAcquireNextImageKHR != nullptr);

    constexpr auto startupSettling = Time::MS {250};
    Threads::runEventLoopFor(startupSettling);

    const auto beforeTimeout = view.renders;
    auto timeout = AcquireTimingOutOnce {};
    view.repaint();

    const auto recovered = Threads::runEventLoopUntil(
        [&] { return view.renders > beforeTimeout; }, Time::MS {1000});

    check(AcquireTimingOutOnce::attempts > 0, "repaint() never acquired an image");
    check(recovered,
          "after an acquire timed out, nothing rendered until the next "
          "repaint() request");
};

// Times the driver's real acquires; EACP_ACQUIRE_STALL_SECONDS sets how long
// it renders (3 s by default).
auto tSteadyRenderingNeverStallsOnAcquire =
    test("Present/steadyRenderingNeverStallsOnAcquire") = []
{
    if (noDeviceOrDisplay())
        return;

    auto view = CountingView {};
    auto window = Graphics::Window {windowSized(320, 240)};
    showWith(window, view);

    view.setContinuous(true);

    check(
        Threads::runEventLoopUntil([&] { return view.renders > 0; }, presentTimeout),
        "continuous mode never presented a frame");
    check(vkAcquireNextImageKHR != nullptr);

    constexpr auto startupSettling = Time::MS {250};
    Threads::runEventLoopFor(startupSettling);

    const auto seconds = acquireStallSeconds();
    const auto rendersBefore = view.renders;

    {
        auto timings = AcquireTimings {};
        Threads::runEventLoopFor(
            Time::MS {static_cast<std::int64_t>(seconds * 1000.0)});
    }

    view.setContinuous(false);

    const auto rendered = view.renders - rendersBefore;
    const auto summary = AcquireTimings::summary();

    std::printf("Present/steadyRenderingNeverStallsOnAcquire: %d frames in %.1f s, "
                "%s\n",
                rendered,
                seconds,
                summary.c_str());
    std::fflush(stdout);

    constexpr auto minimumFramesPerSecond = 10.0;
    const auto minimumFrames = static_cast<int>(seconds * minimumFramesPerSecond);

    check(rendered >= minimumFrames
              && AcquireTimings::durations.size() >= minimumFrames,
          Strings::format("too few frames to judge acquire timing: {} rendered and "
                          "{} acquires in {:.1f} s, at least {} wanted",
                          rendered,
                          AcquireTimings::durations.size(),
                          seconds,
                          minimumFrames));

    check(AcquireTimings::stalls == 0,
          "vkAcquireNextImageKHR stalled during steady rendering: " + summary);
};

auto tResizeFollowsTheView = test("Present/resizeReachesTheSwapchain") = []
{
    if (noDeviceOrDisplay())
        return;

    auto content = Graphics::View {};
    auto view = CountingView {};

    content.addSubview(view);
    view.setBounds({0.f, 0.f, 160.f, 120.f});

    auto window = Graphics::Window {windowSized(320, 240)};
    showWith(window, content);

    check(
        Threads::runEventLoopUntil([&] { return view.renders > 0; }, presentTimeout),
        "no frame was presented within the timeout");

    const auto scale = view.backingScale();

    check(scale > 0.f);
    check(matchesPixels(view.lastWidth, 160.f, scale));
    check(matchesPixels(view.lastHeight, 120.f, scale));

    const auto before = view.renders;

    view.setBounds({0.f, 0.f, 200.f, 100.f});

    check(Threads::runEventLoopUntil(
              [&]
              {
                  return view.renders > before
                         && matchesPixels(
                             view.lastWidth, 200.f, view.backingScale());
              },
              presentTimeout),
          "the swapchain never followed the view's new size");

    check(matchesPixels(view.lastHeight, 100.f, view.backingScale()));
};

// Weston has wp_viewporter, so a Wayland subsurface stretches whatever it is
// given and the swapchain shrinks; an X11 child window takes its own size and
// nothing else, so there the scale is recorded and the swapchain stays whole.
auto tRenderScaleReachesTheSwapchain =
    test("Present/renderScaleReachesTheSwapchain") = []
{
    if (noDeviceOrDisplay())
        return;

    auto content = Graphics::View {};
    auto view = CountingView {};
    auto notifications = 0;
    view.onBackingScaleChanged = [&](float) { ++notifications; };

    content.addSubview(view);
    view.setBounds({0.f, 0.f, 160.f, 120.f});

    auto window = Graphics::Window {windowSized(320, 240)};
    showWith(window, content);

    check(
        Threads::runEventLoopUntil([&] { return view.renders > 0; }, presentTimeout),
        "no frame was presented within the timeout");

    const auto full = view.backingScale();
    const auto stretches = !embeddingIsPossible();
    const auto expected = stretches ? full * 0.5f : full;

    view.setRenderScale(0.5f);
    check(view.renderScale() == 0.5f);

    check(Threads::runEventLoopUntil(
              [&]
              {
                  return matchesPixels(view.lastWidth, 160.f, expected)
                         && matchesPixels(view.lastHeight, 120.f, expected);
              },
              presentTimeout),
          "the swapchain did not follow the render scale");

    check(view.backingScale() == expected);
    check(view.lastFrameScale == expected);
    check(notifications == (stretches ? 1 : 0));

    view.setRenderScale(1.f);

    check(Threads::runEventLoopUntil(
              [&] { return matchesPixels(view.lastWidth, 160.f, full); },
              presentTimeout),
          "the swapchain did not return to the full size");

    check(matchesPixels(view.lastHeight, 120.f, full));
    check(view.backingScale() == full);
};

auto tVisibilityStopsAndResumes =
    test("Present/hidingStopsFramesAndShowingResumes") = []
{
    if (noDeviceOrDisplay())
        return;

    auto view = CountingView {};
    auto window = Graphics::Window {windowSized(320, 240)};
    showWith(window, view);

    view.setContinuous(true);

    check(Threads::runEventLoopUntil([&] { return view.renders >= 2; },
                                     presentTimeout),
          "continuous mode never got going");

    view.setVisible(false);

    // A frame may still be in flight, so the count is sampled a turn later.
    Threads::runEventLoopFor(Time::MS {200});

    const auto whileHidden = view.renders;
    Threads::runEventLoopFor(Time::MS {300});

    check(view.renders == whileHidden, "a hidden view went on presenting");

    view.setVisible(true);

    check(Threads::runEventLoopUntil([&] { return view.renders > whileHidden; },
                                     presentTimeout),
          "a view that was shown again never presented");
};

auto tSnapshotWorksWithASwapchain =
    test("Present/renderToImageWorksWhilePresenting") = []
{
    if (noDeviceOrDisplay())
        return;

    auto view = CountingView {};
    auto window = Graphics::Window {windowSized(320, 240)};
    showWith(window, view);

    check(
        Threads::runEventLoopUntil([&] { return view.renders > 0; }, presentTimeout),
        "no frame was presented within the timeout");

    auto image = view.renderToImage(1.f);

    check(image.isValid(), "the off-screen snapshot failed while presenting");
    check(image.width() == 320);
    check(image.height() == 240);

    const auto after = view.renders;
    view.renderNow();

    check(view.renders == after + 1, "presenting stopped after a snapshot");
    check(view.everyFrameWasValid);
};

// The VkSwapchainKHR has to go before the wl_surface it was made from.
auto tTeardownAndRebuild = test("Present/aWindowCanBeReplaced") = []
{
    if (noDeviceOrDisplay())
        return;

    {
        auto first = CountingView {};
        auto window = Graphics::Window {windowSized(320, 240)};
        showWith(window, first);

        check(Threads::runEventLoopUntil([&] { return first.renders > 0; },
                                         presentTimeout),
              "the first window never presented");
    }

    // Let the loop turn so anything the teardown deferred has run.
    Threads::runEventLoopFor(Time::MS {100});

    auto second = CountingView {};
    auto window = Graphics::Window {windowSized(256, 192)};
    showWith(window, second);

    check(Threads::runEventLoopUntil([&] { return second.renders > 0; },
                                     presentTimeout),
          "a window built after one was destroyed never presented");
    check(second.everyFrameWasValid);
};

// The same swapchain, in a surface inside somebody else's window. Only on the
// X11 lane: an embedded surface is an X11 child of the id its host handed over
// (plan.md D6), and a Wayland toplevel's handle is a wl_surface rather than an
// id. Tests/Graphics/EmbeddedViewTests is where the surface itself is checked,
// with a host on a connection of its own; here the host is a Window of ours,
// which is all a swapchain needs to be presented into.
auto tEmbeddedViewPresents = test("Present/anEmbeddedViewPresentsIntoItsHost") = []
{
    if (noDeviceOrDisplay() || !embeddingIsPossible())
        return;

    auto host = Graphics::Window {windowSized(320, 240)};
    host.setVisible(true);

    check(
        Threads::runEventLoopUntil([&] { return host.isVisible(); }, presentTimeout),
        "the host window never came up");

    auto view = CountingView {};
    auto embedded = Graphics::EmbeddedView {host.getHandle()};
    embedded.setContentView(view);

    check(
        Threads::runEventLoopUntil([&] { return view.renders > 0; }, presentTimeout),
        "no frame was presented into the embedded surface");

    check(view.everyFrameWasValid, "a drawable Frame reported itself invalid");
    check(view.lastWidth > 0);
    check(view.lastHeight > 0);

    // The surface filled its host, so the swapchain is the host's size - in
    // the pixels the host's own scale makes of those points, since nothing
    // told this surface a scale of its own.
    const auto hostScale = Graphics::primaryDisplay().backingScale;

    check(matchesPixels(view.lastWidth, 320.f, hostScale));
    check(matchesPixels(view.lastHeight, 240.f, hostScale));
};

auto tNoSurfaceStillSnapshots = test("Present/aViewWithNoSurfaceStillSnapshots") = []
{
    if (!Device::shared().isValid())
        return;

    if (displayIsReachable())
        return;

    auto view = CountingView {};
    view.setBounds({0.f, 0.f, 64.f, 48.f});

    // Neither path may block when there is nowhere to present.
    view.renderNow();
    view.repaint();
    Threads::runEventLoopFor(Time::MS {100});

    check(view.renders == 0, "a view with no surface rendered a live frame");

    view.setContinuous(true);
    Threads::runEventLoopFor(Time::MS {200});

    check(view.renders == 0, "a view with no surface animated");
    view.setContinuous(false);

    auto image = view.renderToImage(1.f);

    check(image.isValid());
    check(image.width() == 64);
    check(image.height() == 48);
    check(view.renders == 1, "the snapshot did not run render() exactly once");
    check(view.everyFrameWasValid);
};
