#import <UIKit/UIKit.h>

#include "FilesPlatform.h"

#include "../App/Presenting-iOS.h"
#include "../ObjC/Strings.h"

@interface EacpOpenWithSystemDelegate : NSObject <UIDocumentInteractionControllerDelegate>
@property(nonatomic, assign) UIViewController* presenter;
@end

namespace eacp::Detail
{
namespace
{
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

bool openTargetIsDirectory(NSString* path)
{
    auto directory = BOOL {NO};
    return [[NSFileManager defaultManager] fileExistsAtPath:path
                                                isDirectory:&directory]
           && directory;
}

bool presentDocument(NSURL* url)
{
    auto* presenter = Apps::Detail::presentingController();

    if (!Apps::Detail::canPresentFrom(presenter) || presenter.view == nil)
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
