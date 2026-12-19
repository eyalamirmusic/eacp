#include "Display.h"

#import <Cocoa/Cocoa.h>

namespace eacp::Graphics
{
namespace
{
Rect toScreenPoints(NSRect rect)
{
    const auto primaryTop = NSMaxY(NSScreen.screens.firstObject.frame);

    return {(float) NSMinX(rect),
            (float) (primaryTop - NSMaxY(rect)),
            (float) NSWidth(rect),
            (float) NSHeight(rect)};
}
} // namespace

Display primaryDisplay()
{
    NSScreen* screen = NSScreen.screens.firstObject;

    if (screen == nil)
        return {{0.f, 0.f, 1280.f, 800.f}, {0.f, 0.f, 1280.f, 800.f}, 1.f};

    return {toScreenPoints(screen.frame),
            toScreenPoints(screen.visibleFrame),
            (float) screen.backingScaleFactor};
}

bool primaryPointerIsTouch()
{
    return false;
}
} // namespace eacp::Graphics
