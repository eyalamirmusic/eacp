#include "EventLoop.h"
#include "../App/App.h"
#include "../App/AppEnvironment.h"
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#include <cstdlib>

namespace eacp::Threads
{
namespace
{
// The app's startup callback, deferred until a UIScene connects so the window is
// created with a live scene after activation (not from an early run-loop source,
// which iOS warns about and, under the debugger on recent iOS, asserts on).
Callback pendingLaunch;
bool launched = false;
bool appInitialized = false;
int nestedPumps = 0;

struct NestedPump
{
    NestedPump() { ++nestedPumps; }
    ~NestedPump() { --nestedPumps; }

    NestedPump(const NestedPump&) = delete;
    NestedPump& operator=(const NestedPump&) = delete;
};

bool quitEndsHeadlessApp()
{
    return appInitialized && nestedPumps == 0
           && Apps::getAppEnvironment().headless;
}
} // namespace

void runPendingLaunch()
{
    if (launched)
        return;

    launched = true;

    if (pendingLaunch)
        pendingLaunch();
}
} // namespace eacp::Threads

// The scene lifecycle eacp adopts (declared in the bundle's
// UIApplicationSceneManifest). The window is created here, once the scene exists.
@interface EACPSceneDelegate : UIResponder <UIWindowSceneDelegate>
@end

@implementation EACPSceneDelegate
- (void)scene:(UIScene*)scene
    willConnectToSession:(UISceneSession*)session
                 options:(UISceneConnectionOptions*)connectionOptions
{
    eacp::Threads::runPendingLaunch();
}
@end

@interface EACPAppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation EACPAppDelegate
- (BOOL)application:(UIApplication*)application
    didFinishLaunchingWithOptions:(NSDictionary*)launchOptions
{
    auto* center = [NSNotificationCenter defaultCenter];
    [center addObserverForName:UIApplicationDidEnterBackgroundNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification*) {
                      eacp::Apps::Detail::setSuspended(true);
                    }];
    [center addObserverForName:UIApplicationWillEnterForegroundNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification*) {
                      eacp::Apps::Detail::setSuspended(false);
                    }];
    return YES;
}

// Fallback for bundles that declare no UIScene manifest (apps with a custom
// Info.plist): the scene delegate's willConnect never fires, so launch here once
// the app delegate activates. UIKit only delivers this in the legacy lifecycle —
// scene-based apps get sceneDidBecomeActive instead — so the two paths never both
// run, and runPendingLaunch is guarded to fire once regardless.
- (void)applicationDidBecomeActive:(UIApplication*)application
{
    eacp::Threads::runPendingLaunch();
}
@end

namespace eacp::Threads
{
void scheduleStartup(const Callback& func)
{
    // Defer to the scene delegate's willConnect rather than posting to the loop,
    // so the app's window is created after the scene activates.
    pendingLaunch = func;
}

void EventLoop::run()
{
    if (!appInitialized)
    {
        appInitialized = true;
        @autoreleasepool
        {
            char* argv[] = {(char*) "eacp"};
            UIApplicationMain(
                1, argv, nil, NSStringFromClass([EACPAppDelegate class]));
        }
    }
    else
    {
        auto pump = NestedPump {};
        CFRunLoopRun();
    }
}

bool EventLoop::runFor(Time::MS timeout)
{
    auto pump = NestedPump {};
    auto seconds = (CFTimeInterval) timeout.count / 1000.0;
    auto result = CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds, false);
    return result == kCFRunLoopRunStopped;
}

void EventLoop::quit()
{
    // UIApplicationMain never returns, so a headless app (a test runner) ends
    // here, as main() would have after run(): an app with a UI never exits.
    if (quitEndsHeadlessApp())
        std::exit(Apps::Detail::finishRootLoop());

    // Mirror the CFRunLoop semantics of the macOS backend: stop only the
    // innermost pump. An app with a UI never calls exit(): the system and the
    // debugger report it as a crash.
    CFRunLoopStop(CFRunLoopGetCurrent());
}

// Unwinds a nested runFor (Async::waitFor, runEventLoopUntil), and never ends
// the app, headless or not.
void stopEventLoop()
{
    CFRunLoopStop(CFRunLoopGetCurrent());
}

// UIApplicationMain runs the loop for the rest of the process's life, so once
// it has started there is always a loop for callAsync to reach.
bool isEventLoopRunning()
{
    return appInitialized;
}

// No plugin hosts on iOS — an app is always the process executable.
void stopProcessRootLoop() {}
} // namespace eacp::Threads
