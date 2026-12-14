#pragma once

// Where the app's own modal controllers (alerts, pickers, the share sheet)
// are presented from, and what answers a picker's caller. Objective-C++ only.

#import <UIKit/UIKit.h>

#include "App.h"

// A picker's delegate: answers the caller exactly once, with what was picked,
// or with nothing when the sheet is swiped away or never shown. The picker
// itself holds on to it (attachTo:), since its delegate properties are weak.
@interface EACPPickerAnswer : NSObject <UIAdaptivePresentationControllerDelegate>
- (instancetype)initWithCallback:(eacp::Apps::FilesChosenCallback)onChosen;
- (void)answer:(const eacp::Vector<std::string>&)paths;
- (void)attachTo:(UIViewController*)picker;
@end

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

// Presents `picker` from presentingController(), or, when nothing can present
// it, answers `answer` with nothing on a later turn of the event loop.
void presentPicker(UIViewController* picker, EACPPickerAnswer* answer);
} // namespace eacp::Apps::Detail
