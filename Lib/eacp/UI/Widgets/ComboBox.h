#pragma once

#include "Widgets.h"

#include <optional>
#include <string>

namespace eacp::UI
{
// The open list is drawn over the tree, not in a window, and opens upward when
// there is no room below.
class ComboBox final : public Component
{
public:
    explicit ComboBox(std::string placeholderToUse = {});
    ~ComboBox() override;

    void addItem(std::string text);
    void addItems(const Vector<std::string>& textsToAdd);

    // Also deselects.
    void clear();

    int getNumItems() const;

    // Empty for an index that names no item.
    const std::string& getItemText(int index) const;

    // -1 deselects; any other index outside the list is ignored.
    void setSelectedIndex(int index, bool notify = false);
    int getSelectedIndex() const;

    // The selected item, or the placeholder.
    const std::string& getText() const;

    void setPlaceholder(std::string newPlaceholder);

    void setAccentColour(const Color& colour);

    std::function<void(int)> onChange = [](int) {};

    void showPopup();
    void hidePopup();
    bool isPopupOpen() const;

    // In the root's coordinates; empty while closed.
    Rect getPopupBounds() const;

    void paint(Graphics& g) override;
    void resized() override;

    void mouseEnter(const MouseEvent&) override;
    void mouseExit(const MouseEvent&) override;
    void mouseDown(const MouseEvent& event) override;

    // Back with the list closed is passed on.
    bool keyDown(const KeyEvent& event) override;

    void focusLost() override;

private:
    struct Popup final : Component
    {
        explicit Popup(ComboBox& ownerToUse);

        void layout();
        Rect getListBounds() const;
        float getRowHeight() const;

        int rowAt(Point position) const;

        void setHighlightedRow(int row);
        void moveHighlight(int delta);
        int getHighlightedRow() const;

        void setScrollPosition(float newOffset);
        float maximumScroll() const;

        void paint(Graphics& g) override;

        bool hitTest(Point) const override;

        void mouseDown(const MouseEvent& event) override;
        void mouseMove(const MouseEvent& event) override;
        void mouseExit(const MouseEvent&) override;
        bool mouseWheelMove(const MouseEvent& event) override;

        ComboBox& owner;

        float scrollOffset = 0.f;
        int highlighted = -1;
    };

    void itemChosen(int index);
    void stepSelection(int delta);

    Vector<std::string> items;
    std::string placeholder;
    std::optional<Color> accent;
    int selectedIndex = -1;

    std::optional<Popup> popup;
};
} // namespace eacp::UI
