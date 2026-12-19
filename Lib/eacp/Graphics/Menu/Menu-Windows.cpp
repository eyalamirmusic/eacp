#include "Menu.h"

#include <eacp/Core/Utils/Strings.h>
#include "../Window/Window.h"
#include "MenuCommands.h"
#include "Win32Menu.h"

#include <eacp/Core/Utils/Singleton.h>

#include <unordered_map>

namespace eacp::Graphics
{
namespace
{
struct InstalledBar
{
    HMENU menu = nullptr;
    Vector<MenuCommand> commands;
};

std::unordered_map<HWND, InstalledBar>& installedBars()
{
    return Singleton::getImmortal<std::unordered_map<HWND, InstalledBar>>();
}

void appendItem(HMENU parent, const MenuItem& item, unsigned& nextId);

HMENU buildPopup(const Menu& menu, unsigned& nextId)
{
    auto* popup = CreatePopupMenu();

    for (const auto& item: menu.items)
        appendItem(popup, item, nextId);

    return popup;
}

std::wstring toMenuTextEscapingAmpersands(const std::string& text)
{
    auto escaped = std::string {};
    escaped.reserve(text.size());

    for (const auto character: text)
    {
        escaped += character;

        if (character == '&')
            escaped += '&';
    }

    return Strings::widen(escaped);
}

void appendItem(HMENU parent, const MenuItem& item, unsigned& nextId)
{
    switch (classifyMenuEntry(item))
    {
        case MenuEntryKind::Separator:
            AppendMenuW(parent, MF_SEPARATOR, 0, nullptr);
            return;

        case MenuEntryKind::Submenu:
        {
            auto* submenu = buildPopup(*item.submenu, nextId);

            AppendMenuW(parent,
                        MF_POPUP,
                        reinterpret_cast<UINT_PTR>(submenu),
                        toMenuTextEscapingAmpersands(item.title).c_str());
            return;
        }

        case MenuEntryKind::Skipped:
            return;

        case MenuEntryKind::Command:
            break;
    }

    AppendMenuW(parent,
                MF_STRING,
                nextId++,
                toMenuTextEscapingAmpersands(menuItemLabel(item)).c_str());
}
} // namespace

namespace detail
{
bool handleWin32MenuCommand(HWND hwnd, unsigned id)
{
    auto& bars = installedBars();
    const auto found = bars.find(hwnd);

    if (found == bars.end())
        return false;

    const auto* command = findCommand(found->second.commands, id);

    if (command == nullptr)
        return false;

    // Copied: the action may install a new menu bar, freeing the table.
    const auto action = command->action;

    if (action)
        action();

    return true;
}

void updateWin32MenuEnabledState(HWND hwnd)
{
    auto& bars = installedBars();
    const auto found = bars.find(hwnd);

    if (found == bars.end())
        return;

    // Copied: a predicate may install a new menu bar, freeing the table.
    auto* menu = found->second.menu;
    const auto commands = found->second.commands;

    for (const auto& command: commands)
    {
        const auto enabled = command.isEnabled && command.isEnabled();

        EnableMenuItem(
            menu, command.id, MF_BYCOMMAND | (enabled ? MF_ENABLED : MF_GRAYED));

        if (command.isChecked)
            CheckMenuItem(menu,
                          command.id,
                          MF_BYCOMMAND
                              | (command.isChecked() ? MF_CHECKED : MF_UNCHECKED));
    }
}

void removeWin32MenuBar(HWND hwnd)
{
    auto& bars = installedBars();
    const auto found = bars.find(hwnd);

    if (found == bars.end())
        return;

    if (found->second.menu != nullptr)
    {
        SetMenu(hwnd, nullptr);
        DestroyMenu(found->second.menu);
    }

    bars.erase(found);
}
} // namespace detail

namespace
{
// Replaces any bar already on `hwnd`.
void installWin32MenuBar(HWND hwnd, const MenuBar& bar)
{
    if (hwnd == nullptr)
        return;

    detail::removeWin32MenuBar(hwnd);

    auto installed = InstalledBar {};
    installed.menu = CreateMenu();

    auto nextId = 1u;

    for (const auto& menu: bar.menus)
    {
        auto* popup = buildPopup(menu, nextId);

        if (GetMenuItemCount(popup) <= 0)
        {
            DestroyMenu(popup);
            continue;
        }

        AppendMenuW(installed.menu,
                    MF_POPUP,
                    reinterpret_cast<UINT_PTR>(popup),
                    toMenuTextEscapingAmpersands(menu.title).c_str());
    }

    installed.commands = flattenCommands(bar);

    RECT client {};
    GetClientRect(hwnd, &client);

    const auto heightBefore = client.bottom - client.top;

    SetMenu(hwnd, installed.menu);

    DrawMenuBar(hwnd);

    GetClientRect(hwnd, &client);

    if (const auto lost = heightBefore - (client.bottom - client.top); lost > 0)
    {
        RECT frame {};
        GetWindowRect(hwnd, &frame);

        SetWindowPos(hwnd,
                     nullptr,
                     0,
                     0,
                     frame.right - frame.left,
                     (frame.bottom - frame.top) + lost,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    installedBars()[hwnd] = std::move(installed);
}
} // namespace

void setApplicationMenuBar(const MenuBar& bar, Window& window)
{
    installWin32MenuBar(static_cast<HWND>(window.getHandle()), bar);
}

Menu standardApplicationMenu(std::string applicationName)
{
    return Menu {std::move(applicationName)};
}

Menu standardEditMenu()
{
    auto menu = Menu {"Edit"};

    const auto unavailable = [] { return false; };

    menu.add(MenuItem::withAction("Undo", [] {}, commandKey("z"), unavailable));
    menu.add(MenuItem::withAction("Redo", [] {}, commandShiftKey("z"), unavailable));

    menu.addSeparator();

    menu.add(MenuItem::withAction("Cut", [] {}, commandKey("x"), unavailable));
    menu.add(MenuItem::withAction("Copy", [] {}, commandKey("c"), unavailable));
    menu.add(MenuItem::withAction("Paste", [] {}, commandKey("v"), unavailable));

    menu.addSeparator();

    menu.add(
        MenuItem::withAction("Select All", [] {}, commandKey("a"), unavailable));

    return menu;
}
} // namespace eacp::Graphics
