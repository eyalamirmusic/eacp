#pragma once

#include "PopupMenu.h"

#include <eacp/Graphics/Menu/Menu.h>

namespace eacp::UI
{
// A menu bar drawn in the tree; see README.md, "Widgets". Shortcuts are drawn,
// not bound.
class MenuBarComponent final : public Component
{
public:
    struct Style
    {
        float height = 28.f;

        float titlePadding = 10.f;
        float edgeInset = 4.f;

        float highlightInset = 2.f;
        float highlightCornerRadius = 3.f;
    };

    MenuBarComponent();

    // Closes an open menu first, which onOpenMenuChanged hears.
    void setMenuBar(eacp::Graphics::MenuBar newBar);

    const eacp::Graphics::MenuBar& getMenuBar() const;

    int getNumMenus() const;

    // Empty for an index that names none.
    Rect getTitleBounds(int index) const;
    int getTitleAt(Point localPosition) const;

    // Closes any other open menu. False for an index naming no menu or an
    // empty menu.
    bool openMenu(int index);
    void closeMenu();

    // -1 while no menu is open.
    int getOpenMenuIndex() const;
    const PopupMenu& getOpenMenu() const;

    // Before each menu is placed, so a host can grow the tree; -1 once closed.
    std::function<void(int index)> onOpenMenuChanged = [](int) {};

    Style style;

    // onPointerOutside and onSideStep are overwritten by the bar.
    PopupMenu::Options menuOptions;

    static PopupMenu toPopupMenu(const eacp::Graphics::Menu& menu);

    void paint(Graphics& g) override;

    void mouseDown(const MouseEvent& event) override;
    void mouseMove(const MouseEvent& event) override;
    void mouseExit(const MouseEvent&) override;

private:
    float titleWidth(int index) const;
    void menuClosed();
    void pointerOutside(Point rootPosition);
    void step(int direction);

    eacp::Graphics::MenuBar bar;
    PopupMenu popup;
    int openIndex = -1;
    int hoveredIndex = -1;
};
} // namespace eacp::UI
