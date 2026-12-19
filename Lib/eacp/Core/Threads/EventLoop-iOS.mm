#include "EventLoop.h"
#include "../App/App.h"
#include "../App/AppEnvironment.h"
#include "../App/AppEvents.h"
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#include <cstdlib>

namespace eacp::Threads
{
namespace
{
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

- (void)applicationDidBecomeActive:(UIApplication*)application
{
    eacp::Threads::runPendingLaunch();
}
@end

namespace eacp::Threads
{
void scheduleStartup(const Callback& func)
{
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
    if (quitEndsHeadlessApp())
        std::exit(Apps::Detail::finishRootLoop());

    CFRunLoopStop(CFRunLoopGetCurrent());
}

void stopEventLoop()
{
    CFRunLoopStop(CFRunLoopGetCurrent());
}

bool isEventLoopRunning()
{
    return appInitialized;
}

void stopProcessRootLoop() {}
} // namespace eacp::Threads
