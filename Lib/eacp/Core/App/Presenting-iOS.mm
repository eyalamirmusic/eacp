#import <objc/runtime.h>

#include "Presenting-iOS.h"
#include "../Threads/EventLoop.h"

static char pickerAnswerKey;

@implementation EACPPickerAnswer
{
    eacp::Apps::FilesChosenCallback _onChosen;
    bool _answered;
}

- (instancetype)initWithCallback:(eacp::Apps::FilesChosenCallback)onChosen
{
    self = [super init];

    if (self != nil)
    {
        _onChosen = std::move(onChosen);
        _answered = false;
    }

    return self;
}

- (void)answer:(const eacp::Vector<std::string>&)paths
{
    if (_answered)
        return;

    _answered = true;
    _onChosen(paths);
}

- (void)attachTo:(UIViewController*)picker
{
    objc_setAssociatedObject(
        picker, &pickerAnswerKey, self, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    picker.presentationController.delegate = self;
}

// A sheet swiped away, which a picker does not always report as a cancel.
- (void)presentationControllerDidDismiss:(UIPresentationController*)controller
{
    [self answer:eacp::Vector<std::string> {}];
}
@end

namespace eacp::Apps::Detail
{
static UIViewController* topmostOf(UIViewController* controller)
{
    while (controller.presentedViewController != nil)
        controller = controller.presentedViewController;

    return controller;
}

static UIWindow* keyWindowOf(UIWindowScene* scene)
{
    for (UIWindow* window in scene.windows)
    {
        if (window.isKeyWindow)
            return window;
    }

    return scene.windows.firstObject;
}

UIViewController* presentingController()
{
    auto* fallback = (UIViewController*) nil;

    for (UIScene* scene in [UIApplication sharedApplication].connectedScenes)
    {
        if (! [scene isKindOfClass:[UIWindowScene class]])
            continue;

        auto* root = keyWindowOf((UIWindowScene*) scene).rootViewController;

        if (root == nil)
            continue;

        if (scene.activationState == UISceneActivationStateForegroundActive)
            return topmostOf(root);

        if (fallback == nil)
            fallback = root;
    }

    return fallback != nil ? topmostOf(fallback) : nil;
}

bool canPresentFrom(UIViewController* controller)
{
    return controller != nil && ! controller.isBeingPresented
           && ! controller.isBeingDismissed;
}

void presentPicker(UIViewController* picker, EACPPickerAnswer* answer)
{
    [answer attachTo:picker];

    auto* presenter = presentingController();

    if (canPresentFrom(presenter))
    {
        [presenter presentViewController:picker animated:YES completion:nil];

        if (picker.presentingViewController != nil)
            return;
    }

    Threads::callAsync([answer] { [answer answer:Vector<std::string> {}]; });
}
} // namespace eacp::Apps::Detail
