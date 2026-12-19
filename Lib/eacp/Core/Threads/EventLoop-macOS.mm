#include "EventLoop.h"
#include "EventLoop-macOS.h"
#include "../App/App.h"
#include "../App/AppEvents.h"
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

NSApplicationTerminateReply applicationShouldTerminate(id, SEL, NSApplication*)
{
    Apps::requestQuit();
    return NSTerminateCancel;
}

BOOL applicationShouldHandleReopen(id, SEL, NSApplication*, BOOL)
{
    callAsync([] { Apps::getReopenHandler()(); });
    return NO;
}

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

void enterRootRunLoop()
{
    assert(! s_inRootRunLoop
           && "EventLoop::run must not be called recursively. "
              "Use EventLoop::runFor for nested loops.");

    s_inRootRunLoop = true;
    s_quitRequested = false;
    configureAppForLoopOwnership();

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
    if (!s_inRootRunLoop && s_nestedDepth == 0)
        return;

    s_quitRequested = true;

    if (s_nestedDepth == 0 && s_inRootRunLoop)
        [getApp() stop:nil];

    [getApp() postEvent:makeWakeEvent() atStart:YES];
}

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

    [getApp() stop:nil];
    [getApp() postEvent:makeWakeEvent() atStart:YES];
}

void scheduleStartup(const Callback& func)
{
    callAsync(func);
}
} // namespace eacp::Threads
