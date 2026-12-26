#include "EditMenu-iOS.h"
#include "View.h"

namespace eacp::Graphics
{
namespace
{
CGRect editMenuTarget(const View& view)
{
    const auto& menu = view.getEditMenu();

    if (!menu.has_value())
        return CGRectNull;

    const auto target = menu->target();

    return CGRectMake(target.x, target.y, target.w, target.h);
}
} // namespace

std::optional<EditAction> editActionFor(SEL action)
{
    if (action == @selector(cut:))
        return EditAction::Cut;

    if (action == @selector(copy:))
        return EditAction::Copy;

    if (action == @selector(paste:))
        return EditAction::Paste;

    if (action == @selector(selectAll:))
        return EditAction::SelectAll;

    return {};
}
} // namespace eacp::Graphics

@interface EacpEditMenuDelegate : NSObject
{
@public
    eacp::Graphics::View* view;
    eacp::ObjC::Ptr<NSObject> shown;
}
@end

@implementation EacpEditMenuDelegate

- (void)closedBySystem
{
    shown.release();
    view->editMenuClosedBySystem([NSProcessInfo processInfo].systemUptime);
}

- (void)menuControllerWillHide:(NSNotification*)notification
{
    if (shown.get() != nil)
        [self closedBySystem];
}

@end

API_AVAILABLE(ios(16.0))
@interface EacpEditMenuDelegate (Interaction) <UIEditMenuInteractionDelegate>
@end

@implementation EacpEditMenuDelegate (Interaction)

- (CGRect)editMenuInteraction:(UIEditMenuInteraction*)interaction
    targetRectForConfiguration:(UIEditMenuConfiguration*)configuration
    API_AVAILABLE(ios(16.0))
{
    if (configuration != shown.get())
        return CGRectNull;

    return eacp::Graphics::editMenuTarget(*view);
}

- (void)editMenuInteraction:(UIEditMenuInteraction*)interaction
    willDismissMenuForConfiguration:(UIEditMenuConfiguration*)configuration
                           animator:(id<UIEditMenuInteractionAnimating>)animator
    API_AVAILABLE(ios(16.0))
{
    if (configuration == shown.get())
        [self closedBySystem];
}

@end

namespace eacp::Graphics
{
IOSEditMenu::IOSEditMenu(View& view, UIView* nativeView)
    : target(ObjC::attachPtr(nativeView))
    , delegate(ObjC::makePtr<EacpEditMenuDelegate>())
{
    delegate.get()->view = &view;

    if (@available(iOS 16.0, *))
    {
        auto* editMenu =
            [[UIEditMenuInteraction alloc] initWithDelegate:delegate.get()];

        interaction = editMenu;
        [nativeView addInteraction:editMenu];
        return;
    }

    [[NSNotificationCenter defaultCenter]
        addObserver:delegate.get()
           selector:@selector(menuControllerWillHide:)
               name:UIMenuControllerWillHideMenuNotification
             object:nil];
}

IOSEditMenu::~IOSEditMenu()
{
    dismiss();

    if (@available(iOS 16.0, *))
        [target.get()
            removeInteraction:(UIEditMenuInteraction*) interaction.get()];
    else
        [[NSNotificationCenter defaultCenter] removeObserver:delegate.get()];
}

void IOSEditMenu::present()
{
    const auto rect = editMenuTarget(*delegate.get()->view);

    if (@available(iOS 16.0, *))
    {
        const auto source = CGPointMake(CGRectGetMidX(rect), CGRectGetMinY(rect));
        auto* configuration =
            [UIEditMenuConfiguration configurationWithIdentifier:nil
                                                     sourcePoint:source];

        delegate.get()->shown = ObjC::attachPtr<NSObject>(configuration);
        [(UIEditMenuInteraction*) interaction.get()
            presentEditMenuWithConfiguration:configuration];
        return;
    }

    auto* controller = [UIMenuController sharedMenuController];

    delegate.get()->shown = ObjC::attachPtr<NSObject>(controller);
    [controller showMenuFromView:target.get() rect:rect];
}

void IOSEditMenu::dismiss()
{
    if (delegate.get()->shown.get() == nil)
        return;

    delegate.get()->shown.release();

    if (@available(iOS 16.0, *))
        [(UIEditMenuInteraction*) interaction.get() dismissMenu];
    else
        [[UIMenuController sharedMenuController] hideMenu];
}

void IOSEditMenu::reposition()
{
    if (delegate.get()->shown.get() == nil)
        return;

    if (@available(iOS 16.0, *))
        [(UIEditMenuInteraction*) interaction.get()
            updateVisibleMenuPositionAnimated:YES];
    else
        [[UIMenuController sharedMenuController]
            showMenuFromView:target.get()
                        rect:editMenuTarget(*delegate.get()->view)];
}
} // namespace eacp::Graphics
