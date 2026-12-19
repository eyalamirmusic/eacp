#pragma once

#import <UIKit/UIKit.h>

#include "FilePicker.h"

// Answers the caller exactly once. attachTo: makes the picker retain it.
@interface EACPPickerAnswer : NSObject <UIAdaptivePresentationControllerDelegate>
- (instancetype)initWithCallback:(eacp::Apps::FilesChosenCallback)onChosen;
- (void)answer:(const eacp::Vector<std::string>&)paths;
- (void)attachTo:(UIViewController*)picker;
@end

namespace eacp::Apps::Detail
{
// Nil when no scene has a root view controller yet.
UIViewController* presentingController();

bool canPresentFrom(UIViewController* controller);

// When nothing can present it, answers `answer` empty on a later loop turn.
void presentPicker(UIViewController* picker, EACPPickerAnswer* answer);
} // namespace eacp::Apps::Detail
