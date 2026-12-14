#import <UIKit/UIKit.h>

#include "FilesPlatform.h"

#include "../ObjC/Strings.h"

// iOS and iPadOS: a URL goes to its handler through UIApplication, as on macOS
// it goes through NSWorkspace; a file is shown in a UIDocumentInteractionController,
// as a Quick Look preview where the system can draw one and else as the "Open
// in..." menu of the apps that take its type. There is no file manager to show
// a folder in or select an item from, so a directory and revealInFileManager
// answer false.

@interface EacpOpenWithSystemDelegate : NSObject <UIDocumentInteractionControllerDelegate>
@property(nonatomic, assign) UIViewController* presenter;
@end

namespace eacp::Detail
{
namespace
{
// The one open in progress: UIKit keeps neither the controller nor its
// delegate alive while it is on screen.
struct OpenWithSystemSession
{
    void end()
    {
        controller.delegate = nil;
        [controller release];
        [delegate release];
        controller = nil;
        delegate = nil;
    }

    // From the controller's own delegate callback, so later rather than while
    // it is still on the stack, and only if no newer open has replaced it.
    void endLater(UIDocumentInteractionController* ended)
    {
        dispatch_async(dispatch_get_main_queue(), ^{
          if (controller == ended)
              end();
        });
    }

    UIDocumentInteractionController* controller = nil;
    EacpOpenWithSystemDelegate* delegate = nil;
};

OpenWithSystemSession& openSession()
{
    static auto session = OpenWithSystemSession {};
    return session;
}

UIViewController* openTopmostOf(UIViewController* controller)
{
    while (controller.presentedViewController != nil
           && !controller.presentedViewController.isBeingDismissed)
        controller = controller.presentedViewController;

    return controller;
}

UIWindow* openKeyWindowOf(UIWindowScene* scene)
{
    for (UIWindow* window in scene.windows)
        if (window.isKeyWindow)
            return window;

    return scene.windows.firstObject;
}

// The topmost controller of the foreground scene's key window, else of any
// scene's. Private until a shared presenter helper lands in Core/App.
UIViewController* openPresentingController()
{
    auto* fallback = (UIViewController*) nil;

    for (UIScene* scene in [UIApplication sharedApplication].connectedScenes)
    {
        if (![scene isKindOfClass:[UIWindowScene class]])
            continue;

        auto* root = openKeyWindowOf((UIWindowScene*) scene).rootViewController;

        if (root == nil)
            continue;

        if (scene.activationState == UISceneActivationStateForegroundActive)
            return openTopmostOf(root);

        if (fallback == nil)
            fallback = root;
    }

    return fallback != nil ? openTopmostOf(fallback) : nil;
}

bool openTargetIsDirectory(NSString* path)
{
    auto directory = BOOL {NO};
    return [[NSFileManager defaultManager] fileExistsAtPath:path
                                                isDirectory:&directory]
           && directory;
}

bool presentDocument(NSURL* url)
{
    auto* presenter = openPresentingController();

    if (presenter == nil || presenter.view == nil)
        return false;

    auto& session = openSession();
    session.end();

    session.delegate = [[EacpOpenWithSystemDelegate alloc] init];
    session.delegate.presenter = presenter;
    session.controller =
        [[UIDocumentInteractionController interactionControllerWithURL:url] retain];
    session.controller.delegate = session.delegate;

    if ([session.controller presentPreviewAnimated:YES])
        return true;

    // On an iPad the menu is a popover, which needs somewhere to point.
    auto* view = presenter.view;
    auto bounds = view.bounds;
    auto anchor = CGRectMake(bounds.origin.x + bounds.size.width / 2,
                             bounds.origin.y + bounds.size.height / 2,
                             1,
                             1);

    if ([session.controller presentOptionsMenuFromRect:anchor
                                                inView:view
                                              animated:YES])
        return true;

    session.end();
    return false;
}
} // namespace
} // namespace eacp::Detail

@implementation EacpOpenWithSystemDelegate

- (UIViewController*)documentInteractionControllerViewControllerForPreview:
    (UIDocumentInteractionController*)controller
{
    return self.presenter;
}

- (void)documentInteractionControllerDidEndPreview:
    (UIDocumentInteractionController*)controller
{
    eacp::Detail::openSession().endLater(controller);
}

- (void)documentInteractionControllerDidDismissOptionsMenu:
    (UIDocumentInteractionController*)controller
{
    eacp::Detail::openSession().endLater(controller);
}

@end

namespace eacp::Detail
{
// UIKit is the main thread's, so a call from any other is handed there and
// answers true once it is: the presentation itself is UIKit's to refuse.
bool openWithSystem(const FilePath& target)
{
    auto* path = Strings::toNSString(target.str());

    if (path == nil || openTargetIsDirectory(path))
        return false;

    auto* url = [NSURL fileURLWithPath:path];

    if ([NSThread isMainThread])
        return presentDocument(url);

    dispatch_async(dispatch_get_main_queue(), ^{
      presentDocument(url);
    });

    return true;
}

bool revealInFileManager(const FilePath& /*target*/)
{
    return false;
}

// openURL:options:completionHandler: is asynchronous and may be called from
// any thread; true is the hand-off, not the handler's answer, as on macOS.
// A URL with no scheme names no handler and is refused here.
bool openUrlWithSystem(const std::string& url)
{
    if (url.empty())
        return false;

    auto* nsUrl = [NSURL URLWithString:Strings::toNSString(url)];

    if (nsUrl == nil || nsUrl.scheme.length == 0)
        return false;

    [[UIApplication sharedApplication] openURL:nsUrl
                                       options:@{}
                             completionHandler:nil];
    return true;
}
} // namespace eacp::Detail
