#import <AppKit/AppKit.h>
#include "AppKitMenu.h"
#include <eacp/Core/ObjC/RuntimeClass.h>
#include <eacp/Core/ObjC/Strings.h>

namespace eacp::Graphics
{
namespace
{
// The target owns its "state" pointer and deletes it in dealloc.
struct MenuTargetState
{
    MenuAction action;
    MenuEnabled isEnabled;
    MenuChecked isChecked;
};

MenuTargetState* getMenuTargetState(id self)
{
    return (MenuTargetState*) ObjC::getIvar<void*>(self, "state");
}

void menuTargetTrigger(id self, SEL, id)
{
    auto& action = getMenuTargetState(self)->action;

    if (action)
        action();
}

BOOL menuTargetValidate(id self, SEL, id item)
{
    auto* state = getMenuTargetState(self);

    if (state->isChecked)
        [(NSMenuItem*) item
            setState:state->isChecked() ? NSControlStateValueOn
                                        : NSControlStateValueOff];

    return state->isEnabled ? state->isEnabled() : YES;
}

void menuTargetDealloc(id self, SEL)
{
    delete getMenuTargetState(self);
    ObjC::sendSuper<void>(self, [NSObject class], @selector(dealloc));
}

Class getMenuTargetClass()
{
    static auto instance = []
    {
        auto builder = new ObjC::RuntimeClass<NSObject>("EacpMenuTarget");

        builder->addIvar<void*>("state");
        builder->addMethod(@selector(trigger:), menuTargetTrigger);
        builder->addMethod(@selector(validateMenuItem:), menuTargetValidate);
        builder->addMethod(@selector(dealloc), menuTargetDealloc);

        builder->registerClass();
        return builder;
    }();

    return instance->get();
}

NSEventModifierFlags toModifierFlags(const ModifierKeys& mods)
{
    auto flags = NSEventModifierFlags(0);

    if (mods.command)
        flags |= NSEventModifierFlagCommand;
    if (mods.shift)
        flags |= NSEventModifierFlagShift;
    if (mods.alt)
        flags |= NSEventModifierFlagOption;
    if (mods.control)
        flags |= NSEventModifierFlagControl;

    return flags;
}

NSMenuItem* buildAppKitMenuItem(const MenuItem& item, MenuTargets& targets)
{
    if (item.isSeparator)
        return [NSMenuItem separatorItem];

    auto* title = Strings::toNSString(item.title);

    if (item.submenu)
    {
        auto* submenuItem = [[NSMenuItem alloc] initWithTitle:title
                                                       action:nil
                                                keyEquivalent:@""];
        auto* nsSubmenu = buildAppKitMenu(*item.submenu, targets);
        nsSubmenu.title = title;
        [submenuItem setSubmenu:nsSubmenu];
        return submenuItem;
    }

    auto* keyEquiv = item.shortcut ? Strings::toNSString(item.shortcut->key) : @"";
    auto* nsItem = [[NSMenuItem alloc] initWithTitle:title
                                              action:@selector(trigger:)
                                       keyEquivalent:keyEquiv];

    if (item.shortcut)
        nsItem.keyEquivalentModifierMask = toModifierFlags(item.shortcut->modifiers);

    if (! item.responderSelector.empty())
    {
        nsItem.action =
            NSSelectorFromString(Strings::toNSString(item.responderSelector));
        return nsItem;
    }

    auto target = makeActionTarget(item.action, item.isEnabled, item.isChecked);
    nsItem.target = target.get();

    targets.add(std::move(target));
    return nsItem;
}
} // namespace

NSMenu* buildAppKitMenu(const Menu& menu, MenuTargets& targets)
{
    auto* nsMenu = [[NSMenu alloc] initWithTitle:Strings::toNSString(menu.title)];

    for (auto& item: menu.items)
        [nsMenu addItem:buildAppKitMenuItem(item, targets)];

    return nsMenu;
}

ObjC::Ptr<NSObject> makeActionTarget(const MenuAction& action,
                                     const MenuEnabled& isEnabled,
                                     const MenuChecked& isChecked)
{
    auto target = ObjC::Ptr<NSObject> {[[getMenuTargetClass() alloc] init]};
    ObjC::getIvar<void*>(target.get(), "state") = new MenuTargetState();

    auto* state = getMenuTargetState(target.get());
    state->action = action;
    state->isEnabled = isEnabled;
    state->isChecked = isChecked;

    return target;
}

} // namespace eacp::Graphics
