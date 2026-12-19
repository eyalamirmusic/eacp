#pragma once

#import <AppKit/AppKit.h>
#include "Menu.h"
#include <eacp/Core/ObjC/ObjC.h>

namespace eacp::Graphics
{
// Menu items hold their targets weakly: keep these alive as long as the menu.
using MenuTargets = Vector<ObjC::Ptr<NSObject>>;

// Appends every target it creates to `targets`.
NSMenu* buildAppKitMenu(const Menu& menu, MenuTargets& targets);

// For an NSButton's @selector(trigger:); keep the target alive as long as the
// button. Null predicates mean always enabled and no checkmark.
ObjC::Ptr<NSObject> makeActionTarget(const MenuAction& action,
                                     const MenuEnabled& isEnabled = {},
                                     const MenuChecked& isChecked = {});
} // namespace eacp::Graphics
