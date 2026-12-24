#import <UIKit/UIKit.h>

#include "GPUView.h"
#include "GPUViewBacking-Apple.h"

namespace eacp::GPU
{
double platformBackingScale(GPUView& view)
{
    auto* nativeView = (__bridge UIView*) view.getHandle();

    auto scale = nativeView.contentScaleFactor;

    return scale > 0.0 ? scale : 1.0;
}

double platformMaximumFramesPerSecond(GPUView& view)
{
    auto* nativeView = (__bridge UIView*) view.getHandle();
    UIScreen* screen = nativeView.window.windowScene.screen;

    if (screen == nil)
        screen = UIScreen.mainScreen;

    return (double) screen.maximumFramesPerSecond;
}

ViewVisibility platformViewVisibility(GPUView& view)
{
    auto* nativeView = (__bridge UIView*) view.getHandle();

    return decideViewVisibility({.hasWindow = nativeView.window != nil,
                                 .viewHidden = nativeView.hidden == YES});
}

bool platformIsInLiveResize(GPUView&)
{
    return false;
}

void platformSetDisplaySync(void*, bool) {}

bool platformHasDisplaySync(void*)
{
    return true;
}

void* platformObserveWindowVisibility(const Callback&)
{
    return nullptr;
}

void platformStopObservingWindowVisibility(void*) {}
} // namespace eacp::GPU
