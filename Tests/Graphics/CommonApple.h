#pragma once

#include <TargetConditionals.h>

#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#else
#import <AppKit/AppKit.h>
#endif

#include <eacp/Graphics/Window/Window.h>

#if TARGET_OS_IPHONE
template <typename HandleOwner>
UIView* uiViewOf(HandleOwner& owner)
{
    return (__bridge UIView*) owner.getHandle();
}
#else
template <typename HandleOwner>
NSView* nsViewOf(HandleOwner& owner)
{
    return (__bridge NSView*) owner.getHandle();
}

inline NSWindow* nsWindowOf(eacp::Graphics::Window& window)
{
    return (__bridge NSWindow*) window.getHandle();
}
#endif
