#pragma once

#import <UIKit/UIKit.h>

namespace eacp::Apps::Detail
{
// Where a modal goes on iOS: the topmost view controller of the foreground
// scene's key window, else of any scene's, so one raised while the app is
// coming back still finds somewhere to go. Nil when no scene has a root view
// controller yet.
UIViewController* presentingController();

// UIKit refuses, with only a console warning, to present from a controller
// that is itself being presented or dismissed, as a modal raised from another
// one's handler finds the first one.
bool canPresentFrom(UIViewController* controller);
} // namespace eacp::Apps::Detail
