#pragma once

#include "Widgets.h"

#include <memory>
#include <optional>
#include <string>

namespace eacp::UI
{
struct PopupMenuStyle
{
    static PopupMenuStyle fromTheme(const Theme& theme);

    Color background = defaultTheme().get(ThemeKeys::panel);
    Color outline = defaultTheme().get(ThemeKeys::outline);
    Color text = defaultTheme().get(ThemeKeys::text);
    Color disabledText = defaultTheme().get(ThemeKeys::dimText).withAlpha(0.55f);
    Color highlight = defaultTheme().get(ThemeKeys::accentDim);
    Color highlightedText = defaultTheme().get(ThemeKeys::text);
    Color separator = defaultTheme().get(ThemeKeys::outline);
    Color tick = defaultTheme().get(ThemeKeys::accent);
    Color headerText = defaultTheme().get(ThemeKeys::dimText);
    Color arrow = defaultTheme().get(ThemeKeys::dimText);

    // Empty draws in the host's font.
    std::optional<Font> font;

    FontStyle headerStyle = FontStyle::Bold;

    float itemHeight = 24.f;
    float separatorHeight = 9.f;

    // sidePadding, when given, replaces padding at the rows' sides.
    float padding = 4.f;
    std::optional<float> sidePadding;
    float cornerRadius = 5.f;
    float outlineThickness = 1.f;

    // Never rounder than the panel's cornerRadius.
    eacp::Graphics::Insets highlightInsets;
    float highlightCornerRadius = 3.f;

    // The tick column is kept whether or not any item is ticked.
    float textInset = 8.f;
    float tickWidth = 16.f;

    float arrowWidth = 16.f;
    float shortcutGap = 24.f;

    float scrollArrowHeight = 14.f;
};

enum class PopupMenuPlacement
{
    // Flips above when there is more room there.
    Below,
    Above,

    // Top edges aligned; flips left when there is no room on the right.
    Right
};

struct PopupMenuOptions
{
    float minimumWidth = 0.f;

    PopupMenuPlacement placement = PopupMenuPlacement::Below;

    PopupMenuStyle style;

    // Seconds the pointer rests on an item before a submenu opens or closes.
    double subMenuDelay = 0.2;

    // For a menu bar. onPointerOutside gets the pointer in the root's
    // coordinates whenever it moves outside every panel; onSideStep gets -1 or 1
    // for a Left or Right the menu does not use. Either may close the menu.
    std::function<void(Point)> onPointerOutside;
    std::function<void(int)> onSideStep;
};

// Drawn over the tree, not in a window; a click outside closes it and is
// consumed. Destroying an open menu closes it without a result.
class PopupMenu
{
public:
    using Style = PopupMenuStyle;
    using Placement = PopupMenuPlacement;
    using Options = PopupMenuOptions;

    struct Item
    {
        Item();
        ~Item();

        // Copies the submenu too.
        Item(const Item& other);
        Item& operator=(const Item& other);

        Item(Item&& other) noexcept;
        Item& operator=(Item&& other) noexcept;

        bool canHighlight() const;

        bool hasSubMenu() const;

        std::string text;

        // 0 is what a menu closed without a choice reports.
        int id = 0;

        bool enabled = true;
        bool ticked = false;
        bool isSeparator = false;
        bool isSectionHeader = false;

        // Drawn only; the menu binds no keys.
        std::string shortcutText;

        std::unique_ptr<PopupMenu> subMenu;

        // Run when the item is chosen, before onResult.
        std::function<void()> action;
    };

    PopupMenu();
    ~PopupMenu();

    // Copies the items only. A menu moved from while open closes without a
    // result.
    PopupMenu(const PopupMenu& other);
    PopupMenu& operator=(const PopupMenu& other);
    PopupMenu(PopupMenu&& other) noexcept;
    PopupMenu& operator=(PopupMenu&& other) noexcept;

    // The returned reference lasts until the next item is added.
    Item&
        addItem(int id, std::string text, bool enabled = true, bool ticked = false);

    // onResult is told 0 for this item.
    Item& addItem(std::string text,
                  std::function<void()> action,
                  bool enabled = true,
                  bool ticked = false);

    Item& addItem(Item item);

    Item& addSeparator();

    // Never highlighted or chosen.
    Item& addSectionHeader(std::string text);

    // A submenu item's choice reaches this menu's onResult, not the submenu's.
    Item& addSubMenu(std::string text, PopupMenu subMenu, bool enabled = true);

    // Closes an open menu first, without a result.
    void clear();

    int getNumItems() const;
    bool isEmpty() const;
    const Item& getItem(int index) const;

    // A menu already open closes first, reporting 0. False for an empty menu or
    // a component not in a hosted tree.
    bool showAt(Component& parentForTree,
                Rect anchorInParentSpace,
                const Options& options = {});

    // Top-left corner at the event's position.
    bool showAtMouse(Component& source,
                     const MouseEvent& event,
                     const Options& options = {});

    // Reports 0.
    void dismiss();

    bool isShowing() const;

    // Once per show, with the chosen id or 0. Called after the panels close and
    // focus is restored, so it may show or destroy this menu.
    std::function<void(int)> onResult = [](int) {};

    // In the root's coordinates; depth 0 is the menu, each next depth a submenu.
    // Empty, or -1, for a depth that is not open.
    int getNumOpenPanels() const;
    Rect getPanelBounds(int depth = 0) const;

    // Scrolled, and possibly outside the panel.
    Rect getItemBounds(int depth, int index) const;

    int getHighlightedIndex(int depth = 0) const;
    float getScrollPosition(int depth = 0) const;

private:
    class Overlay;

    void close(int result, std::function<void()> action, bool restoreFocus);
    void closeSilently();

    Vector<Item> items;
    std::unique_ptr<Overlay> overlay;
};
} // namespace eacp::UI
