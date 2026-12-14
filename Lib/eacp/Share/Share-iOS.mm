#import <UIKit/UIKit.h>

#include "Share-Apple.h"

#include <eacp/Core/App/Presenting-iOS.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Graphics/View/View.h>

namespace eacp::Share::Detail
{
// How long the sheet waits for somewhere to be presented from: a scene still
// connecting at launch, a view controller mid-transition.
constexpr auto presentRetries = 50;
constexpr auto presentRetryDelay = Time::MS {100};

static ShareResult resultFor(BOOL completed, NSError* error)
{
    if (error != nil)
        return ShareResult::failed;

    return completed ? ShareResult::shared : ShareResult::cancelled;
}

static CGRect toCGRect(const Graphics::Rect& rect)
{
    return CGRectMake(rect.x, rect.y, rect.w, rect.h);
}

// Only an iPad presents the sheet as a popover, and UIKit throws if a popover
// has nothing to point at; on an iPhone there is no popover controller.
static void anchorPopover(UIActivityViewController* sheet,
                          UIViewController* presenter,
                          const ShareOptions& options)
{
    auto* popover = sheet.popoverPresentationController;

    if (popover == nil)
        return;

    auto* view = options.anchorView != nullptr
                     ? (UIView*) options.anchorView->getHandle()
                     : (UIView*) nil;

    if (view != nil && view.window != nil)
    {
        popover.sourceView = view;
        popover.sourceRect = options.anchorBounds.isEmpty()
                                 ? view.bounds
                                 : toCGRect(options.anchorBounds);
        return;
    }

    auto* host = presenter.view;
    popover.sourceView = host;
    popover.sourceRect =
        CGRectMake(CGRectGetMidX(host.bounds), CGRectGetMidY(host.bounds), 0, 0);
    popover.permittedArrowDirections = 0;
}

static UIActivityViewController* makeSheet(const ShareOptions& options,
                                           const ShareCallback& onFinished)
{
    auto* sheet = [[[UIActivityViewController alloc]
        initWithActivityItems:shareItemsFor(options)
        applicationActivities:nil] autorelease];

    auto callback = onFinished;

    sheet.completionWithItemsHandler =
        ^(UIActivityType, BOOL completed, NSArray*, NSError* error) {
          callback(resultFor(completed, error));
        };

    return sheet;
}

static void presentSheet(const ShareOptions& options,
                         const ShareCallback& onFinished,
                         int retriesLeft)
{
    auto retry = [&]
    {
        if (retriesLeft == 0)
        {
            LOG("Share: no view controller to present the share sheet from");
            onFinished(ShareResult::failed);
            return;
        }

        Threads::callAfter(presentRetryDelay,
                           [options, onFinished, retriesLeft]
                           { presentSheet(options, onFinished, retriesLeft - 1); });
    };

    auto* presenter = Apps::Detail::presentingController();

    if (!Apps::Detail::canPresentFrom(presenter))
    {
        retry();
        return;
    }

    auto* sheet = makeSheet(options, onFinished);
    anchorPopover(sheet, presenter, options);
    [presenter presentViewController:sheet animated:YES completion:nil];

    if (sheet.presentingViewController == nil)
        retry();
}

bool platformCanShare()
{
    return true;
}

void shareNative(const ShareOptions& options, ShareCallback onFinished)
{
    presentSheet(options, firstCallOnly(std::move(onFinished)), presentRetries);
}
} // namespace eacp::Share::Detail
