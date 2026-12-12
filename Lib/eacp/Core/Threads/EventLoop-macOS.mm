#include "EventLoop.h"
#include "EventLoop-macOS.h"
#include "../App/App.h"
#include "../ObjC/ObjC.h"
#include "../ObjC/RuntimeClass.h"
#include "../Utils/Environment.h"
#import <Foundation/Foundation.h>
#import <Cocoa/Cocoa.h>

#include <atomic>
#include <vector>

namespace eacp::Threads
{
namespace
{
// Atomic because isEventLoopRunning() is asked from any thread.
std::atomic<bool> s_inRootRunLoop = false;
std::atomic<int> s_nestedDepth = 0;
bool s_quitRequested = false;
bool s_appLaunching = false;

std::vector<Callback>& getLaunchFinishedCallbacks()
{
    static auto callbacks = std::vector<Callback>();
    return callbacks;
}

void applicationDidFinishLaunching(id, SEL, NSNotification*)
{
    s_appLaunching = false;

    auto callbacks = std::move(getLaunchFinishedCallbacks());
    getLaunchFinishedCallbacks().clear();

    for (auto& callback: callbacks)
        callback();
}

// terminate: (Cmd+Q, Dock ▸ Quit, quit Apple Events) calls exit() without
// unwinding run<T>(); cancel it and put the request to the app instead
// (Apps::requestQuit, which consults Apps::setQuitHandler and exempts a
// logout) — by default that stops the loop so the normal teardown runs, or
// refuses, leaving a tray-resident app alive. The reply is NSTerminateCancel
// either way: accepting means unwinding the loop ourselves, never letting
// Cocoa call exit() out from under run<T>().
NSApplicationTerminateReply applicationShouldTerminate(id, SEL, NSApplication*)
{
    Apps::requestQuit();
    return NSTerminateCancel;
}

// Dock-icon click while no window is visible. The app decides what "come
// back" means (Apps::setReopenHandler); returning NO suppresses AppKit's
// default un-miniaturize pass.
//
// Deferred rather than run here: showing a window is the least re-entrant
// thing an app can be asked to do from inside an AppKit delegate callback,
// and a handler that builds a WebView on first use has no business running
// while AppKit is mid-activation.
BOOL applicationShouldHandleReopen(id, SEL, NSApplication*, BOOL)
{
    callAsync([] { Apps::getReopenHandler()(); });
    return NO;
}

// AppKit sends this on every FRESH launch ('oapp'), which is not a reopen —
// dispatching the reopen handler here surfaces the window of an app that
// deliberately started hidden. Answering NO is also what keeps AppKit from
// following up with applicationOpenUntitledFile:.
BOOL applicationShouldOpenUntitledFile(id, SEL, NSApplication*)
{
    return NO;
}

id createAppTerminationBridge()
{
    static auto cls = []
    {
        auto builder =
            new ObjC::RuntimeClass<NSObject>("EacpAppTerminationBridge");
        builder->addProtocol(@protocol(NSApplicationDelegate));
        builder->addMethod(@selector(applicationDidFinishLaunching:),
                           applicationDidFinishLaunching);
        builder->addMethod(@selector(applicationShouldTerminate:),
                           applicationShouldTerminate);
        builder->addMethod(
            @selector(applicationShouldHandleReopen:hasVisibleWindows:),
            applicationShouldHandleReopen);
        builder->addMethod(@selector(applicationShouldOpenUntitledFile:),
                           applicationShouldOpenUntitledFile);
        builder->registerClass();
        return builder->get();
    }();

    return [[cls alloc] init];
}

NSApplicationActivationPolicy activationPolicyFromBundle()
{
    auto* info = [[NSBundle mainBundle] infoDictionary];

    if ([info[@"LSBackgroundOnly"] boolValue])
        return NSApplicationActivationPolicyProhibited;

    if ([info[@"LSUIElement"] boolValue])
        return NSApplicationActivationPolicyAccessory;

    return NSApplicationActivationPolicyRegular;
}

NSApplication* getApp()
{
    return [NSApplication sharedApplication];
}

// Installing the termination delegate and activation policy is what makes
// this eacp copy "the app" — only the copy that runs the root loop may do
// it. An eacp inside a dlopen-hosted plugin shares NSApp with the host and
// must never overwrite the host's delegate or policy, so this lives in
// enterRootRunLoop, not in getApp().
void configureAppForLoopOwnership()
{
    static auto once = []
    {
        auto* application = getApp();
        s_appLaunching = ! application.running;
        [application setActivationPolicy:activationPolicyFromBundle()];

        static auto delegate = ObjC::Ptr<NSObject>(createAppTerminationBridge());
        [application setDelegate:(id<NSApplicationDelegate>) delegate.get()];

        Apps::Detail::observeSystemPowerOff();

        return 0;
    }();
    (void) once;
}

// Single wrapper around [NSApp run]. Apple says NSApplication's run
// is not safe to call recursively, so the guard here keeps the
// invariant in one place: callers that need a bounded inner loop
// use EventLoop::runFor (polled) instead.
void enterRootRunLoop()
{
    assert(! s_inRootRunLoop
           && "EventLoop::run must not be called recursively. "
              "Use EventLoop::runFor for nested loops.");

    s_inRootRunLoop = true;
    s_quitRequested = false;
    configureAppForLoopOwnership();

    // Loop ownership is advertised through the process environment so it
    // crosses eacp copies: a plugin-hosted app's quit reads it to know the
    // running loop is eacp's to stop (see stopProcessRootLoop).
    setEnv("EACP_ROOT_LOOP", "1");
    [getApp() run];
    setEnv("EACP_ROOT_LOOP", "0");

    s_inRootRunLoop = false;
}

NSEvent* makeWakeEvent()
{
    return [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                              location:NSMakePoint(0, 0)
                         modifierFlags:0
                             timestamp:0
                          windowNumber:0
                               context:nil
                               subtype:0
                                 data1:0
                                 data2:0];
}

// Waiting inside nextEventMatchingMask:untilDate: under a live [NSApp run]
// returns a posted event only on the next display-refresh wake, a frame
// late; runFor blocks in CFRunLoopRunInMode instead and only drains here.
void dispatchPendingEvents()
{
    while (! s_quitRequested)
    {
        auto* event = [getApp() nextEventMatchingMask:NSEventMaskAny
                                            untilDate:[NSDate distantPast]
                                               inMode:NSDefaultRunLoopMode
                                              dequeue:YES];
        if (! event)
            return;

        [getApp() sendEvent:event];
    }
}
} // namespace

void EventLoop::run()
{
    enterRootRunLoop();
}

bool EventLoop::runFor(Time::MS timeout)
{
    s_nestedDepth++;
    s_quitRequested = false;

    auto deadline = Time::Deadline {timeout};

    // The first pass runs whatever the deadline: a run loop given no time
    // still runs the blocks already queued, so callAsync work posted before
    // the call is never skipped.
    do
    {
        dispatchPendingEvents();

        if (s_quitRequested)
            break;

        auto remainingSecs = (double) deadline.remaining().count / 1000.0;
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, remainingSecs, true);
    } while (! s_quitRequested && ! deadline.expired());

    auto stopped = s_quitRequested;
    s_quitRequested = false;
    s_nestedDepth--;
    return stopped;
}

void EventLoop::quit()
{
    // An eacp copy that never entered a loop — eacp statically linked into
    // a dlopen-hosted plugin — has nothing to quit, and NSApp belongs to
    // the host. Quitting the application is the host's decision.
    if (!s_inRootRunLoop && s_nestedDepth == 0)
        return;

    s_quitRequested = true;

    // [NSApp stop:] applies to the active [NSApp run]. If a nested
    // runFor is on top, its polling loop reads s_quitRequested
    // directly — we only need to wake it via the dummy event.
    if (s_nestedDepth == 0 && s_inRootRunLoop)
        [getApp() stop:nil];

    [getApp() postEvent:makeWakeEvent() atStart:YES];
}

// quit() already ends only the innermost pump, a nested runFor before the root.
void stopEventLoop()
{
    getEventLoop().quit();
}

bool Detail::isRootQuitPending()
{
    return s_quitRequested && s_nestedDepth == 0 && s_inRootRunLoop;
}

bool Detail::isAppLaunching()
{
    return s_appLaunching;
}

void Detail::callWhenAppFinishedLaunching(const Callback& func)
{
    if (! s_appLaunching)
    {
        func();
        return;
    }

    getLaunchFinishedCallbacks().push_back(func);
}

void Detail::resumeQuitAfterModal()
{
    if (isRootQuitPending())
    {
        [getApp() stop:nil];
        [getApp() postEvent:makeWakeEvent() atStart:YES];
    }
}

bool isEventLoopRunning()
{
    return s_inRootRunLoop || s_nestedDepth > 0
           || getEnvFlag("EACP_ROOT_LOOP");
}

void stopProcessRootLoop()
{
    if (!getEnvFlag("EACP_ROOT_LOOP"))
        return;

    // NSApp is shared by every copy in the process, so stopping it from
    // here reaches the root loop no matter which eacp copy entered it.
    [getApp() stop:nil];
    [getApp() postEvent:makeWakeEvent() atStart:YES];
}

void scheduleStartup(const Callback& func)
{
    callAsync(func);
}
} // namespace eacp::Threads
