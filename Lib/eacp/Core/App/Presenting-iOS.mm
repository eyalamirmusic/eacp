#include "Presenting-iOS.h"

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
} // namespace eacp::Apps::Detail
