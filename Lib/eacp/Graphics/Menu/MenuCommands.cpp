#include "MenuCommands.h"

#include <eacp/Core/Utils/Strings.h>

namespace eacp::Graphics
{
namespace
{
void collect(const Menu& menu, Vector<MenuCommand>& out, unsigned& nextId)
{
    for (const auto& item: menu.items)
    {
        switch (classifyMenuEntry(item))
        {
            case MenuEntryKind::Separator:
            case MenuEntryKind::Skipped:
                continue;

            case MenuEntryKind::Submenu:
                collect(*item.submenu, out, nextId);
                continue;

            case MenuEntryKind::Command:
                break;
        }

        auto command = MenuCommand {};
        command.id = nextId++;
        command.action = item.action;
        command.isEnabled = item.isEnabled;
        command.isChecked = item.isChecked;

        out.add(std::move(command));
    }
}

const MenuItem* findShortcutIn(const Menu& menu, const KeyEvent& event)
{
    for (const auto& item: menu.items)
    {
        switch (classifyMenuEntry(item))
        {
            case MenuEntryKind::Separator:
            case MenuEntryKind::Skipped:
                continue;

            case MenuEntryKind::Submenu:
                if (const auto* found = findShortcutIn(*item.submenu, event))
                    return found;

                continue;

            case MenuEntryKind::Command:
                break;
        }

        if (item.shortcut && matchesShortcut(*item.shortcut, event) && item.isEnabled
            && item.isEnabled())
            return &item;
    }

    return nullptr;
}

bool keepChoosableItems(Menu& menu)
{
    auto kept = Vector<MenuItem> {};
    auto anyChoosable = false;

    for (auto& item: menu.items)
    {
        switch (classifyMenuEntry(item))
        {
            case MenuEntryKind::Skipped:
                continue;

            case MenuEntryKind::Submenu:
            {
                auto submenu = *item.submenu;

                if (!keepChoosableItems(submenu))
                    continue;

                item.submenu = std::make_shared<Menu>(std::move(submenu));
                anyChoosable = true;
                break;
            }

            case MenuEntryKind::Command:
                anyChoosable = true;
                break;

            case MenuEntryKind::Separator:
                break;
        }

        kept.add(item);
    }

    menu.items = std::move(kept);
    return anyChoosable;
}

std::string keyText(const std::string& key)
{
    return Strings::capitalize(key);
}
} // namespace

MenuEntryKind classifyMenuEntry(const MenuItem& item)
{
    if (item.isSeparator)
        return MenuEntryKind::Separator;

    if (item.submenu)
        return MenuEntryKind::Submenu;

    if (!item.responderSelector.empty())
        return MenuEntryKind::Skipped;

    return MenuEntryKind::Command;
}

Vector<MenuCommand> flattenCommands(const MenuBar& bar, unsigned firstId)
{
    auto commands = Vector<MenuCommand> {};
    auto nextId = firstId;

    for (const auto& menu: bar.menus)
        collect(menu, commands, nextId);

    return commands;
}

const MenuCommand* findCommand(const Vector<MenuCommand>& commands, unsigned id)
{
    for (const auto& command: commands)
        if (command.id == id)
            return &command;

    return nullptr;
}

std::string acceleratorText(const KeyEquivalent& shortcut)
{
    const auto key = keyText(shortcut.key);

    if (key.empty())
        return {};

    auto text = std::string {};

    if (shortcut.modifiers.control || shortcut.modifiers.command)
        text += "Ctrl+";

    if (shortcut.modifiers.alt)
        text += "Alt+";

    if (shortcut.modifiers.shift)
        text += "Shift+";

    return text + key;
}

std::string menuItemLabel(const MenuItem& item)
{
    const auto accelerator =
        item.shortcut ? acceleratorText(*item.shortcut) : std::string {};

    if (accelerator.empty())
        return item.title;

    return item.title + "\t" + accelerator;
}

bool matchesShortcut(const KeyEquivalent& shortcut, const KeyEvent& event)
{
    const auto& wanted = shortcut.modifiers;
    const auto& held = event.modifiers;

    if (held.control != (wanted.control || wanted.command) || held.command
        || held.alt != wanted.alt || held.shift != wanted.shift)
        return false;

    return shortcut.key.size() == 1
           && Strings::toLower(event.charactersIgnoringModifiers)
                  == Strings::toLower(shortcut.key);
}

const MenuItem* findShortcutItem(const MenuBar& bar, const KeyEvent& event)
{
    if (event.type != KeyEventType::Down)
        return nullptr;

    for (const auto& menu: bar.menus)
        if (const auto* found = findShortcutIn(menu, event))
            return found;

    return nullptr;
}

MenuBar visibleMenuBar(const MenuBar& bar)
{
    auto visible = MenuBar {};

    for (auto menu: bar.menus)
        if (keepChoosableItems(menu))
            visible.add(std::move(menu));

    return visible;
}
} // namespace eacp::Graphics
