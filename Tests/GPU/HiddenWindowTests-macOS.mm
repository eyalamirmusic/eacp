#import <Cocoa/Cocoa.h>

#include "Common.h"

#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/Time.h>

#include <algorithm>

// A continuous GPUView in a window that is minimised or ordered out stops
// rendering, keeps the main thread free, and resumes when the window is back.
// The window is moved with NSWindow calls from the test itself, never input.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace
{
struct CountingView final : GPUView
{
    void render(Frame& frame) override
    {
        ++renders;
        auto pass = frame.beginPass({});
    }

    void update(Threads::FrameTime) override { ++updates; }

    NSWindow* getNativeWindow() { return ((__bridge NSView*) getHandle()).window; }

    int renders = 0;
    int updates = 0;
};

bool noDeviceOrDisplay()
{
    return !Device::shared().isValid() || Apps::getAppEnvironment().headless;
}

// The longest single event-loop slice seen is how long the main thread was
// unavailable to anything else queued on it.
struct PumpResult
{
    bool done = false;
    double longestSliceMilliseconds = 0.0;
};

PumpResult pumpUntilMeasuring(Time::MS limit, const std::function<bool()>& done)
{
    constexpr auto slice = Time::MS {8};

    auto result = PumpResult {};
    auto deadline = Time::Deadline {limit};

    while (!deadline.expired())
    {
        if (done())
        {
            result.done = true;
            return result;
        }

        auto stopwatch = Time::Stopwatch {};
        Threads::runEventLoopFor(slice);
        result.longestSliceMilliseconds =
            std::max(result.longestSliceMilliseconds, stopwatch.elapsedMilliseconds());
    }

    result.done = done();
    return result;
}

double longestSliceWhilePumping(Time::MS duration)
{
    return pumpUntilMeasuring(duration, [] { return false; }).longestSliceMilliseconds;
}

constexpr auto presentTimeout = Time::MS {3000};
constexpr auto settleTime = Time::MS {200};
constexpr auto hiddenObservation = Time::MS {500};

// The window server reports a window off screen only once it has acted on
// orderOut or finished the minimise animation: about 300 ms and 550 ms on an
// idle Mac, and seconds on a loaded CI runner.
constexpr auto windowServerTimeout = Time::MS {10000};

// The stall these cases exist to catch is nextDrawable giving up, which takes a
// full second. Half of that still catches it, and leaves room for the
// scheduling hiccups of a runner with more test processes than cores.
constexpr auto nextDrawableTimeoutMilliseconds = 1000.0;
constexpr auto longestAcceptableStallMilliseconds = nextDrawableTimeoutMilliseconds / 2;
constexpr auto windowWidth = 320;
constexpr auto windowHeight = 240;

Graphics::WindowOptions makeTestWindowOptions()
{
    return {.title = "eacp hidden window tests",
            .width = windowWidth,
            .height = windowHeight};
}

bool isWindowOnScreen(NSWindow* window)
{
    return (window.occlusionState & NSWindowOcclusionStateVisible) != 0;
}

// A machine whose screen is locked or asleep reports every window occluded, so
// the visible half of these cases cannot run there.
bool startsRendering(CountingView& view)
{
    constexpr auto framesToSee = 3;

    const auto rendered = Threads::runEventLoopUntil(
        [&]
        {
            return view.renders >= framesToSee
                   && isWindowOnScreen(view.getNativeWindow());
        },
        presentTimeout);

    if (rendered)
        return true;

    LOG("HiddenWindow: skipped, the test window never rendered on screen");
    return false;
}

bool hasLeftScreen(NSWindow* window)
{
    return Threads::runEventLoopUntil([&] { return !isWindowOnScreen(window); },
                                      windowServerTimeout);
}

// The window server takes as long to bring a restored window back as it takes
// to report one gone, and a screen that sleeps or locks meanwhile never brings
// it back at all.
bool hasReturnedToScreen(NSWindow* window)
{
    if (Threads::runEventLoopUntil([&] { return isWindowOnScreen(window); },
                                   windowServerTimeout))
        return true;

    LOG("HiddenWindow: skipped, the restored window never came back on screen");
    return false;
}

// Above every ordinary window, so one that a test running beside this one
// opens cannot cover it: the window server reports a covered window occluded,
// and a continuous view pauses in a window that has left the screen.
void raiseAboveOtherWindows(CountingView& view)
{
    view.getNativeWindow().level = NSFloatingWindowLevel;
}

// A window that reached the screen and left it again, as when the display
// sleeps or locks, is paused by design: minimisedWindowStopsAndResumes pins
// that, so a view in such a window cannot show whether it renders on.
struct ScreenWatch
{
    void sample(NSWindow* window)
    {
        if (isWindowOnScreen(window))
            wasOnScreen = true;
        else if (wasOnScreen)
            leftScreen = true;
    }

    bool wasOnScreen = false;
    bool leftScreen = false;
};

// Fifteen frames in three seconds cannot be reached if nextDrawable is timing
// out (one second each once the three drawables are spent), and the stall
// bound catches a single timeout on its own. Measuring starts after the first
// frame, so the window server's work of bringing a new window up is not
// counted as a stall of the view.
void checkRendersContinuously(CountingView& view)
{
    constexpr auto framesToSee = 15;
    constexpr auto limit = Time::MS {3000};

    auto watch = ScreenWatch {};
    auto watched = [&](const std::function<bool()>& done)
    {
        return [&watch, &view, done]
        {
            watch.sample(view.getNativeWindow());
            return done();
        };
    };

    auto hasRendered = [&] { return view.renders > 0; };
    auto hasRenderedEnough = [&]
    { return view.renders >= framesToSee && view.updates >= framesToSee; };

    const auto firstFrame =
        Threads::runEventLoopUntil(watched(hasRendered), presentTimeout);
    const auto result = pumpUntilMeasuring(limit, watched(hasRenderedEnough));

    if (watch.leftScreen)
    {
        LOG("HiddenWindow: skipped, the window left the screen while measured");
        return;
    }

    check(firstFrame,
          "a continuous view that was never on screen did not render a frame");

    if (!result.done)
        LOGF("HiddenWindow: {} renders and {} updates in {} ms",
             view.renders,
             view.updates,
             limit.count);

    check(result.done, "a continuous view that was never on screen did not render");
    check(result.longestSliceMilliseconds < longestAcceptableStallMilliseconds,
          "rendering a view that was never on screen stalled the main thread");
}

NSView* nativeViewOf(GPUView& view)
{
    return (__bridge NSView*) view.getHandle();
}

NSWindow* makeWindowNeverOrderedIn()
{
    auto* window = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(0, 0, windowWidth, windowHeight)
                  styleMask:NSWindowStyleMaskTitled
                    backing:NSBackingStoreBuffered
                      defer:NO];
    window.releasedWhenClosed = NO;
    return window;
}

void checkStaysStoppedAndResponsive(CountingView& view)
{
    Threads::runEventLoopFor(settleTime);

    const auto rendersBefore = view.renders;
    const auto updatesBefore = view.updates;
    const auto longestStall = longestSliceWhilePumping(hiddenObservation);

    check(view.renders == rendersBefore, "frames kept rendering while hidden");
    check(view.updates == updatesBefore, "update() kept running while hidden");
    check(longestStall < longestAcceptableStallMilliseconds,
          "the main thread stalled while the window was hidden");
}
} // namespace

auto tMinimisedStops = test("HiddenWindow/minimisedWindowStopsAndResumes") = []
{
    if (noDeviceOrDisplay())
        return;

    auto view = CountingView {};
    auto window = Graphics::Window {makeTestWindowOptions()};
    window.setContentView(view);
    window.setVisible(true);
    raiseAboveOtherWindows(view);
    view.setContinuous(true);

    if (!startsRendering(view))
        return;

    auto* nativeWindow = view.getNativeWindow();
    [nativeWindow miniaturize:nil];

    if (!hasLeftScreen(nativeWindow))
    {
        LOGF("HiddenWindow: still on screen after miniaturize, miniaturized {}",
             nativeWindow.isMiniaturized == YES);
        check(false, "the minimised window never left the screen");
        return;
    }

    checkStaysStoppedAndResponsive(view);

    [nativeWindow deminiaturize:nil];
    const auto rendersBefore = view.renders;

    if (!hasReturnedToScreen(nativeWindow))
        return;

    check(Threads::runEventLoopUntil([&] { return view.renders > rendersBefore; },
                                     presentTimeout),
          "rendering did not resume after the window was restored");
};

// The cases below run headless too: a window that never reached the screen has
// no occlusion change to come, so it must render exactly as a visible one.
auto tNeverOrderedIn =
    test("HiddenWindow/aWindowNeverOrderedInRendersContinuously") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = CountingView {};
    auto* window = makeWindowNeverOrderedIn();
    [window.contentView addSubview:nativeViewOf(view)];
    view.setBounds({0.f, 0.f, (float) windowWidth, (float) windowHeight});
    view.setContinuous(true);

    checkRendersContinuously(view);

    view.setContinuous(false);
    [nativeViewOf(view) removeFromSuperview];
    [window release];
};

auto tEacpWindow = test("HiddenWindow/aShownEacpWindowRendersContinuously") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = CountingView {};
    auto window = Graphics::Window {makeTestWindowOptions()};
    window.setContentView(view);
    window.setVisible(true);
    raiseAboveOtherWindows(view);
    view.setContinuous(true);

    checkRendersContinuously(view);
};

auto tNoWindow = test("HiddenWindow/aViewWithNoWindowRendersContinuously") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = CountingView {};
    view.setBounds({0.f, 0.f, (float) windowWidth, (float) windowHeight});

    // Nothing lays out a view in no window, so it is sized by hand, as the
    // MultiView cases size theirs.
    view.resizeStarted();
    view.setContinuous(true);

    checkRendersContinuously(view);
};

auto tOrderedOutStops = test("HiddenWindow/orderedOutWindowStopsAndResumes") = []
{
    if (noDeviceOrDisplay())
        return;

    auto view = CountingView {};
    auto window = Graphics::Window {makeTestWindowOptions()};
    window.setContentView(view);
    window.setVisible(true);
    raiseAboveOtherWindows(view);
    view.setContinuous(true);

    if (!startsRendering(view))
        return;

    auto* nativeWindow = view.getNativeWindow();
    [nativeWindow orderOut:nil];

    if (!hasLeftScreen(nativeWindow))
    {
        check(false, "the ordered-out window never left the screen");
        return;
    }

    checkStaysStoppedAndResponsive(view);

    [nativeWindow orderFrontRegardless];
    const auto rendersBefore = view.renders;

    if (!hasReturnedToScreen(nativeWindow))
        return;

    check(Threads::runEventLoopUntil([&] { return view.renders > rendersBefore; },
                                     presentTimeout),
          "rendering did not resume after the window was shown again");
};
