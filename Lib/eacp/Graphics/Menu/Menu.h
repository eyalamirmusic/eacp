#pragma once

#include "../Graphics/Keyboard.h"

namespace eacp::Graphics
{
using MenuAction = std::function<void()>;

// Asked each time the menu is about to be shown.
using MenuEnabled = std::function<bool()>;

// Asked each time the menu is about to be shown. Null means not checkable.
using MenuChecked = std::function<bool()>;

struct KeyEquivalent
{
    std::string key;
    ModifierKeys modifiers;
};

KeyEquivalent commandKey(std::string key);
KeyEquivalent commandShiftKey(std::string key);
KeyEquivalent commandAltKey(std::string key);

class Menu;

struct MenuItem
{
    static MenuItem separator();
    static MenuItem withAction(
        std::string title,
        MenuAction action = [] {},
        std::optional<KeyEquivalent> shortcut = {},
        MenuEnabled isEnabled = [] { return true; });

    // Sends an Objective-C selector ("copy:") to the focused view; macOS only.
    static MenuItem
        withResponderSelector(std::string title,
                              std::string selector,
                              std::optional<KeyEquivalent> shortcut = {});

    // `action` does the flipping; `isChecked` only reports.
    static MenuItem withCheckableAction(
        std::string title,
        MenuAction action,
        MenuChecked isChecked,
        std::optional<KeyEquivalent> shortcut = {},
        MenuEnabled isEnabled = [] { return true; });

    static MenuItem withSubmenu(std::string title, Menu menu);

    std::string title;
    MenuAction action = [] {};

    // Not consulted for a responder-selector item.
    MenuEnabled isEnabled = [] { return true; };

    // Null when not checkable: check before calling.
    MenuChecked isChecked;

    std::string responderSelector;
    std::optional<KeyEquivalent> shortcut;
    std::shared_ptr<Menu> submenu;
    bool isSeparator = false;
};

class Menu
{
public:
    Menu() = default;
    explicit Menu(std::string title);

    Menu& add(MenuItem item);
    Menu& addSeparator();

    std::string title;
    Vector<MenuItem> items;
};

class MenuBar
{
public:
    MenuBar& add(Menu menu);

    Vector<Menu> menus;
};

class Window;

// Per window on Windows and Linux; app-wide on macOS, where any window will do.
void setApplicationMenuBar(const MenuBar& bar, Window& window);

// The menu an app puts first: the application menu on macOS, "File" with Quit
// on Linux, an empty one the bar leaves out on Windows.
Menu standardApplicationMenu(std::string applicationName);

// A WebView on macOS gets Cmd+X/C/V/A only through this menu.
Menu standardEditMenu();

} // namespace eacp::Graphics
