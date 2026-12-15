#import <Cocoa/Cocoa.h>

#include "Common.h"
#include "../Graphics/CommonApple.h"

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
// A display-link tick calls update() and then waits in nextDrawable before
// render(), so the time between the two is that wait. A tick that updates and
// draws nothing either skipped its frame to let the drawable queue drain,
// which it does only after a frame that waited over half a refresh, or found
// no drawable: nextDrawable gave up after its timeout. That last is the stall
// these cases exist to catch, and it is told apart from a main thread that was
// merely slow, which a loaded runner makes of any part of an event-loop slice.
struct CountingView final : GPUView
{
    void render(Frame& frame) override
    {
        ++renders;

        if (tickIsOpen)
        {
            tickIsOpen = false;
            previous = {.drew = true,
                        .waitMilliseconds = tickClock.elapsedMilliseconds(),
                        .refreshMilliseconds = tickRefreshMilliseconds};
            longestWaitMilliseconds =
                std::max(longestWaitMilliseconds, previous.waitMilliseconds);
        }

        auto pass = frame.beginPass({});
    }

    void update(Threads::FrameTime time) override
    {
        closeTick();
        ++updates;

        tickIsOpen = true;
        tickRefreshMilliseconds = time.delta * 1000.0;
        tickClock.restart();
    }

    // Called by update() and after every event-loop slice, so an empty tick
    // is timed to the first moment the main thread was seen free of it.
    void closeTick()
    {
        if (!tickIsOpen)
            return;

        tickIsOpen = false;

        if (!previous.explainsADrainSkip())
        {
            ++emptyTicks;
            longestEmptyTickMilliseconds = std::max(longestEmptyTickMilliseconds,
                                                    tickClock.elapsedMilliseconds());
        }

        previous = {.drew = false, .refreshMilliseconds = tickRefreshMilliseconds};
    }

    void startMeasuring()
    {
        tickIsOpen = false;
        previous = {};
        emptyTicks = 0;
        longestEmptyTickMilliseconds = 0.0;
        longestWaitMilliseconds = 0.0;
    }

    NSWindow* getNativeWindow() { return ((__bridge NSView*) getHandle()).window; }

    int renders = 0;
    int updates = 0;
    int emptyTicks = 0;
    double longestEmptyTickMilliseconds = 0.0;
    double longestWaitMilliseconds = 0.0;

private:
    struct ClosedTick
    {
        // A tick whose refresh is unknown is given the benefit of the doubt.
        bool explainsADrainSkip() const
        {
            return drew
                   && (refreshMilliseconds <= 0.0
                       || waitMilliseconds > refreshMilliseconds * 0.5);
        }

        bool drew = true;
        double waitMilliseconds = 0.0;
        double refreshMilliseconds = 0.0;
    };

    Time::Stopwatch tickClock;
    bool tickIsOpen = false;
    double tickRefreshMilliseconds = 0.0;
    ClosedTick previous;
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
// full second. Half of that still catches it. A hidden view runs no ticks, so
// there the whole event-loop slice is what is timed.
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

// On a loaded runner AppKit now and then drops a miniaturize: outright: the
// window stays on screen and isMiniaturized never turns true. One that has not
// begun to go by halfway through the wait is asked again.
void minimise(NSWindow* window)
{
    constexpr auto firstRequestTimeout = Time::MS {windowServerTimeout.count / 2};

    auto hasBegun = [window]
    { return window.isMiniaturized || !isWindowOnScreen(window); };

    [window miniaturize:nil];

    if (!Threads::runEventLoopUntil(hasBegun, firstRequestTimeout))
    {
        LOG("HiddenWindow: miniaturize was not acted on, asking again");
        [window miniaturize:nil];
    }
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

// The frames are waited for rather than timed: a loaded runner slows them, and
// the stall the cases are after is caught tick by tick instead. Measuring
// starts after the first frame, so the window server's work of bringing a new
// window up is not counted as a stall of the view.
void checkRendersContinuously(CountingView& view)
{
    constexpr auto framesToSee = 15;
    constexpr auto limit = Time::MS {10000};

    auto watch = ScreenWatch {};
    auto watched = [&](const std::function<bool()>& done)
    {
        return [&watch, &view, done]
        {
            view.closeTick();
            watch.sample(view.getNativeWindow());
            return done();
        };
    };

    auto hasRendered = [&] { return view.renders > 0; };

    const auto firstFrame =
        Threads::runEventLoopUntil(watched(hasRendered), presentTimeout);

    view.startMeasuring();

    const auto firstRenders = view.renders;
    const auto firstUpdates = view.updates;
    auto hasRenderedEnough = [&]
    {
        return view.renders - firstRenders >= framesToSee
               && view.updates - firstUpdates >= framesToSee;
    };

    const auto result = pumpUntilMeasuring(limit, watched(hasRenderedEnough));
    view.closeTick();

    if (watch.leftScreen)
    {
        LOG("HiddenWindow: skipped, the window left the screen while measured");
        return;
    }

    check(firstFrame, "a continuous view did not render a frame");

    LOGF("HiddenWindow: {} renders, {} updates, {} ticks that drew nothing "
         "(longest {:.0f} ms), longest drawable wait {:.0f} ms, longest "
         "event-loop slice {:.0f} ms",
         view.renders - firstRenders,
         view.updates - firstUpdates,
         view.emptyTicks,
         view.longestEmptyTickMilliseconds,
         view.longestWaitMilliseconds,
         result.longestSliceMilliseconds);

    check(result.done, "a continuous view did not keep rendering");
    check(view.longestEmptyTickMilliseconds < longestAcceptableStallMilliseconds,
          "a continuous view stalled the main thread waiting for a drawable");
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
    minimise(nativeWindow);

    if (!hasLeftScreen(nativeWindow))
    {
        // Nothing the view does decides whether AppKit minimises its window,
        // so one it never minimised has no hidden state to judge the view in.
        if (nativeWindow.isMiniaturized != YES)
        {
            LOG("HiddenWindow: skipped, AppKit never minimised the window");
            return;
        }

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
    [window.contentView addSubview:nsViewOf(view)];
    view.setBounds({0.f, 0.f, (float) windowWidth, (float) windowHeight});
    view.setContinuous(true);

    checkRendersContinuously(view);

    view.setContinuous(false);
    [nsViewOf(view) removeFromSuperview];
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
