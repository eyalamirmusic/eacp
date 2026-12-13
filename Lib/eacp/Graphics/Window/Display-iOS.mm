#include "Display.h"

#import <UIKit/UIKit.h>

namespace eacp::Graphics
{
Display primaryDisplay()
{
    UIScreen* screen = UIScreen.mainScreen;

    if (screen == nil)
        return {{0.f, 0.f, 1280.f, 800.f}, {0.f, 0.f, 1280.f, 800.f}, 1.f};

    const auto bounds = Rect {(float) CGRectGetMinX(screen.bounds),
                              (float) CGRectGetMinY(screen.bounds),
                              (float) CGRectGetWidth(screen.bounds),
                              (float) CGRectGetHeight(screen.bounds)};

    // A window is the screen here, so there is no work area distinct from the
    // frame: the safe-area insets an app has to respect belong to the view, not
    // to the display, and are reported where a view can act on them.
    return {bounds, bounds, (float) screen.scale};
}

bool primaryPointerIsTouch()
{
    return true;
}
} // namespace eacp::Graphics
