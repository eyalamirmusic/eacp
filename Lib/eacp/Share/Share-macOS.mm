#import <AppKit/AppKit.h>

#include "Share-Apple.h"

#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/ObjC/RuntimeClass.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Graphics/View/View.h>

// NSSharingServicePicker, the menu of sharing services Finder's Share button
// shows. One delegate object answers both for the picker (which service, or
// none) and for the service picked (shared, or failed), so the session ends on
// whichever speaks last.

namespace eacp::Share::Detail
{
namespace
{
struct PickerSession
{
    ShareCallback onFinished;
    ObjC::Ptr<NSSharingServicePicker> picker;
    ObjC::Ptr<NSObject> delegate;
};

PickerSession*& sessionOf(id delegate)
{
    return (PickerSession*&) ObjC::getIvar<void*>(delegate, "session");
}

// The picker and the delegate are let go of on a later turn, not from inside
// the callback they are still running.
void finish(id delegate, ShareResult result)
{
    auto* session = sessionOf(delegate);

    if (session == nullptr)
        return;

    sessionOf(delegate) = nullptr;
    session->onFinished(result);

    Threads::callAsync(
        [session]
        {
            session->picker.get().delegate = nil;
            delete session;
        });
}

id pickerDelegateForService(id self,
                            SEL,
                            NSSharingServicePicker*,
                            NSSharingService*)
{
    return self;
}

void pickerDidChoose(id self, SEL, NSSharingServicePicker*, NSSharingService* service)
{
    if (service == nil)
        finish(self, ShareResult::cancelled);
}

void serviceDidShare(id self, SEL, NSSharingService*, NSArray*)
{
    finish(self, ShareResult::shared);
}

void serviceDidFail(id self, SEL, NSSharingService*, NSArray*, NSError* error)
{
    auto cancelled = [error.domain isEqualToString:NSCocoaErrorDomain]
                     && error.code == NSUserCancelledError;

    finish(self, cancelled ? ShareResult::cancelled : ShareResult::failed);
}

Class pickerDelegateClass()
{
    static auto* delegateClass = []
    {
        auto builder = new ObjC::RuntimeClass<NSObject>("EacpSharePickerDelegate");

        builder->addIvar<void*>("session");
        builder->addProtocol(@protocol(NSSharingServicePickerDelegate));
        builder->addProtocol(@protocol(NSSharingServiceDelegate));

        builder->addMethod(@selector(sharingServicePicker:delegateForSharingService:),
                           pickerDelegateForService);
        builder->addMethod(@selector(sharingServicePicker:didChooseSharingService:),
                           pickerDidChoose);
        builder->addMethod(@selector(sharingService:didShareItems:), serviceDidShare);
        builder->addMethod(@selector(sharingService:didFailToShareItems:error:),
                           serviceDidFail);

        builder->registerClass();
        return builder;
    }();

    return delegateClass->get();
}

NSView* windowContentView()
{
    auto* window = NSApp.keyWindow != nil ? NSApp.keyWindow : NSApp.mainWindow;

    if (window == nil)
    {
        for (NSWindow* candidate in NSApp.windows)
        {
            if (candidate.isVisible)
            {
                window = candidate;
                break;
            }
        }
    }

    return window.contentView;
}

NSView* anchorViewFor(const ShareOptions& options)
{
    if (options.anchorView != nullptr)
    {
        auto* view = (NSView*) options.anchorView->getHandle();

        if (view != nil && view.window != nil)
            return view;
    }

    return windowContentView();
}

NSRect anchorRectFor(const ShareOptions& options, NSView* view)
{
    auto& bounds = options.anchorBounds;

    if (options.anchorView == nullptr || bounds.isEmpty()
        || (NSView*) options.anchorView->getHandle() != view)
        return view.bounds;

    return NSMakeRect(bounds.x, bounds.y, bounds.w, bounds.h);
}
} // namespace

bool platformCanShare()
{
    return true;
}

void shareNative(const ShareOptions& options, ShareCallback onFinished)
{
    @autoreleasepool
    {
        auto* view = anchorViewFor(options);

        if (view == nil)
        {
            LOG("Share: no window to show the share picker from");
            onFinished(ShareResult::failed);
            return;
        }

        auto* session = new PickerSession;
        session->onFinished = firstCallOnly(std::move(onFinished));

        session->picker = [[NSSharingServicePicker alloc]
            initWithItems:shareItemsFor(options)];
        session->delegate = [[pickerDelegateClass() alloc] init];
        sessionOf(session->delegate.get()) = session;

        auto* picker = session->picker.get();
        picker.delegate = (id<NSSharingServicePickerDelegate>) session->delegate.get();

        // Below the anchor: the views eacp makes are flipped.
        [picker showRelativeToRect:anchorRectFor(options, view)
                            ofView:view
                     preferredEdge:view.isFlipped ? NSRectEdgeMaxY : NSRectEdgeMinY];
    }
}
} // namespace eacp::Share::Detail
