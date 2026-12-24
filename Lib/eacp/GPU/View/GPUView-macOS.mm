#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>
#import <objc/runtime.h>

#include "GPUView.h"
#include "GPUViewBacking-Apple.h"

#include <eacp/Core/App/AppEnvironment.h>

namespace eacp::GPU
{
double platformBackingScale(GPUView& view)
{
    auto* nativeView = (__bridge NSView*) view.getHandle();

    return nativeView.window != nil ? nativeView.window.backingScaleFactor
                                    : NSScreen.mainScreen.backingScaleFactor;
}

namespace
{
// Zero for a panel that does not say.
double currentModeRefreshRate(NSScreen* screen)
{
    auto* number = (NSNumber*) screen.deviceDescription[@"NSScreenNumber"];
    auto mode = CGDisplayCopyDisplayMode((CGDirectDisplayID) number.unsignedIntValue);

    if (mode == nullptr)
        return 0.0;

    const auto rate = CGDisplayModeGetRefreshRate(mode);
    CGDisplayModeRelease(mode);
    return rate;
}
} // namespace

double platformMaximumFramesPerSecond(GPUView& view)
{
    auto* nativeView = (__bridge NSView*) view.getHandle();
    auto* screen = nativeView.window.screen != nil ? nativeView.window.screen
                                                   : NSScreen.mainScreen;

    if (screen == nil)
        return 0.0;

    if (@available(macOS 12.0, *))
        return (double) screen.maximumFramesPerSecond;

    return currentModeRefreshRate(screen);
}

namespace
{
char hasBeenOnScreenKey;

bool isOnScreen(NSWindow* window)
{
    return (window.occlusionState & NSWindowOcclusionStateVisible) != 0;
}

void noteIfOnScreen(NSWindow* window)
{
    if (window != nil && isOnScreen(window))
        objc_setAssociatedObject(
            window, &hasBeenOnScreenKey, @YES, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

bool hasBeenOnScreen(NSWindow* window)
{
    return objc_getAssociatedObject(window, &hasBeenOnScreenKey) != nil;
}
} // namespace

ViewVisibility platformViewVisibility(GPUView& view)
{
    auto* nativeView = (__bridge NSView*) view.getHandle();
    auto* window = nativeView.window;

    noteIfOnScreen(window);

    return decideViewVisibility(
        {.headless = Apps::getAppEnvironment().headless,
         .hasWindow = window != nil,
         .viewHidden = nativeView.isHiddenOrHasHiddenAncestor == YES,
         .windowOnScreen = window != nil && isOnScreen(window),
         .windowMinimised = window.isMiniaturized == YES,
         .windowHasBeenOnScreen = window != nil && hasBeenOnScreen(window)});
}

bool platformIsInLiveResize(GPUView& view)
{
    auto* nativeView = (__bridge NSView*) view.getHandle();
    return nativeView.inLiveResize;
}

void platformSetDisplaySync(void* metalLayer, bool synced)
{
    ((__bridge CAMetalLayer*) metalLayer).displaySyncEnabled = synced ? YES : NO;
}

bool platformHasDisplaySync(void* metalLayer)
{
    return ((__bridge CAMetalLayer*) metalLayer).displaySyncEnabled == YES;
}

void* platformObserveWindowVisibility(const Callback& changed)
{
    auto handler = changed;
    id token = [NSNotificationCenter.defaultCenter
        addObserverForName:NSWindowDidChangeOcclusionStateNotification
                    object:nil
                     queue:NSOperationQueue.mainQueue
                usingBlock:^(NSNotification* notification) {
                  noteIfOnScreen((NSWindow*) notification.object);
                  handler();
                }];

    [token retain];
    return (__bridge void*) token;
}

void platformStopObservingWindowVisibility(void* token)
{
    id observer = (__bridge id) token;
    [NSNotificationCenter.defaultCenter removeObserver:observer];
    [observer release];
}
} // namespace eacp::GPU
