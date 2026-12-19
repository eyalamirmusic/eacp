#pragma once

#include "Menu.h"

namespace eacp::Graphics
{
// The one classification every walk that assigns command ids must switch on,
// so their ids agree.
enum class MenuEntryKind
{
    Separator,
    Submenu,
    Command,

    // A responder-selector item: no id, left out of the menu.
    Skipped
};

MenuEntryKind classifyMenuEntry(const MenuItem& item);

struct MenuCommand
{
    unsigned id = 0;
    MenuAction action = [] {};
    MenuEnabled isEnabled = [] { return true; };

    // Null when the item is not checkable.
    MenuChecked isChecked;
};

// Depth-first in the order a builder appends items. Ids start above 0, which
// Win32 uses for "nothing was chosen".
Vector<MenuCommand> flattenCommands(const MenuBar& bar, unsigned firstId = 1);

const MenuCommand* findCommand(const Vector<MenuCommand>& commands, unsigned id);

// "Ctrl+Shift+P", with `command` printed as Ctrl.
std::string acceleratorText(const KeyEquivalent& shortcut);

// "Save\tCtrl+S", or "Save" with no shortcut.
std::string menuItemLabel(const MenuItem& item);

// `command` and `control` both mean Ctrl, which must be down, with the
// Super/Windows key up. Only a single-character key matches, case aside.
bool matchesShortcut(const KeyEquivalent& shortcut, const KeyEvent& event);

// The first enabled item, depth-first, whose shortcut matches a key press.
// Null for a release.
const MenuItem* findShortcutItem(const MenuBar& bar, const KeyEvent& event);

// Without responder-selector items and the menus left with nothing to choose.
MenuBar visibleMenuBar(const MenuBar& bar);
} // namespace eacp::Graphics
