#include "ComboBox.h"

#include "../Host/ComponentHost.h"

#include <algorithm>
#include <cmath>

namespace eacp::UI
{
namespace
{
constexpr auto listPadding = 4.f;
constexpr auto listGap = 2.f;
constexpr auto textInset = 8.f;

const std::string& emptyText()
{
    static const auto none = std::string {};
    return none;
}
} // namespace

ComboBox::ComboBox(std::string placeholderToUse)
    : placeholder(std::move(placeholderToUse))
{
    setInterceptsMouseClicks(true);
    setWantsKeyboardFocus(true);
    setMouseCursor(eacp::Graphics::MouseCursor::PointingHand);
}

ComboBox::~ComboBox()
{
    hidePopup();
}

void ComboBox::addItem(std::string text)
{
    items.add(std::move(text));
    repaint();
}

void ComboBox::addItems(const Vector<std::string>& textsToAdd)
{
    for (const auto& text: textsToAdd)
        items.add(text);

    repaint();
}

void ComboBox::clear()
{
    hidePopup();

    items.clear();
    selectedIndex = -1;

    repaint();
}

const std::string& ComboBox::getItemText(int index) const
{
    if (index < 0 || index >= items.size())
        return emptyText();

    return items[index];
}

const std::string& ComboBox::getText() const
{
    return selectedIndex >= 0 ? items[selectedIndex] : placeholder;
}

void ComboBox::setSelectedIndex(int index, bool notify)
{
    if (index < -1 || index >= items.size() || index == selectedIndex)
        return;

    selectedIndex = index;
    repaint();

    if (popup.has_value())
        popup->repaint();

    if (notify)
        onChange(selectedIndex);
}

void ComboBox::setPlaceholder(std::string newPlaceholder)
{
    placeholder = std::move(newPlaceholder);
    repaint();
}

void ComboBox::setAccentColour(const Color& colour)
{
    accent = colour;
    repaint();
}

void ComboBox::showPopup()
{
    if (popup.has_value() || items.empty())
        return;

    auto* owner = getHost();

    if (owner == nullptr)
        return;

    auto* root = owner->getRootComponent();

    if (root == nullptr)
        return;

    popup.emplace(*this);

    root->addAndMakeVisible(*popup);

    popup->layout();
    popup->setHighlightedRow(selectedIndex >= 0 ? selectedIndex : 0);

    grabKeyboardFocus();

    repaint();
}

void ComboBox::hidePopup()
{
    if (!popup.has_value())
        return;

    popup.reset();

    repaint();
}

Rect ComboBox::getPopupBounds() const
{
    return popup.has_value() ? popup->getListBounds() : Rect {};
}

void ComboBox::itemChosen(int index)
{
    hidePopup();
    setSelectedIndex(index, true);
}

void ComboBox::stepSelection(int delta)
{
    setSelectedIndex(std::max(0, selectedIndex + delta), true);
}

void ComboBox::resized()
{
    if (popup.has_value())
        popup->layout();
}

void ComboBox::mouseEnter(const MouseEvent&)
{
    repaint();
}

void ComboBox::mouseExit(const MouseEvent&)
{
    repaint();
}

void ComboBox::mouseDown(const MouseEvent&)
{
    showPopup();
}

void ComboBox::focusLost()
{
    hidePopup();
    repaint();
}

bool ComboBox::keyDown(const KeyEvent& event)
{
    using namespace eacp::Graphics;

    if (popup.has_value())
    {
        switch (event.keyCode)
        {
            case KeyCode::UpArrow:
                popup->moveHighlight(-1);
                return true;

            case KeyCode::DownArrow:
                popup->moveHighlight(1);
                return true;

            case KeyCode::Return:
            case KeyCode::KeypadEnter:
            {
                auto row = popup->getHighlightedRow();

                if (row >= 0)
                    itemChosen(row);
                else
                    hidePopup();

                return true;
            }

            case KeyCode::Escape:
            case KeyCode::Back:
                hidePopup();
                return true;

            default:
                return false;
        }
    }

    switch (event.keyCode)
    {
        case KeyCode::UpArrow:
            stepSelection(-1);
            return true;

        case KeyCode::DownArrow:
            stepSelection(1);
            return true;

        case KeyCode::Return:
        case KeyCode::KeypadEnter:
        case KeyCode::Space:
            showPopup();
            return true;

        default:
            return false;
    }
}

void ComboBox::paint(Graphics& g)
{
    const auto& theme = getHostTheme();
    auto area = getLocalBounds();
    auto focused = hasKeyboardFocus();
    auto corner = theme.get(ThemeKeys::comboBoxCorner);

    g.setColour(theme.get(ThemeKeys::panel));
    g.fillRoundedRect(area, corner);

    if (isMouseOver() || popup.has_value())
    {
        g.setColour(theme.get(ThemeKeys::hover));
        g.fillRoundedRect(area, corner);
    }

    g.setColour(focused || popup.has_value()
                    ? accent.value_or(theme.get(ThemeKeys::accent))
                    : theme.get(ThemeKeys::outline));
    g.drawRoundedRect(area, corner, focused || popup.has_value() ? 2.f : 1.f);

    auto arrow = area.fromRight(18.f);
    auto centre = arrow.center();
    auto reach = 4.f;

    g.setColour(theme.get(ThemeKeys::dimText));
    g.drawLine({centre.x - reach, centre.y - reach * 0.5f},
               {centre.x, centre.y + reach * 0.5f},
               1.5f);
    g.drawLine({centre.x, centre.y + reach * 0.5f},
               {centre.x + reach, centre.y - reach * 0.5f},
               1.5f);

    auto text = area;
    text.w -= arrow.w;

    g.setColour(
        theme.get(selectedIndex >= 0 ? ThemeKeys::text : ThemeKeys::dimText));
    g.drawText(getText(), text.inset(textInset, 0.f));
}

ComboBox::Popup::Popup(ComboBox& ownerToUse)
    : owner(ownerToUse)
{
    setInterceptsMouseClicks(true);
}

void ComboBox::Popup::layout()
{
    auto* container = getParentComponent();

    if (container == nullptr)
        return;

    setBounds(container->getLocalBounds());

    setScrollPosition(scrollOffset);
    repaint();
}

float ComboBox::Popup::getRowHeight() const
{
    return std::clamp(owner.getHeight(), 20.f, 30.f);
}

Rect ComboBox::Popup::getListBounds() const
{
    auto* container = getParentComponent();

    if (container == nullptr)
        return {};

    auto area = container->getLocalBounds();

    auto origin = owner.localPointToRoot({});
    auto box = Rect {origin.x, origin.y, owner.getWidth(), owner.getHeight()};

    auto wanted = (float) owner.getNumItems() * getRowHeight() + listPadding * 2.f;

    auto below = area.bottom() - box.bottom() - listGap;
    auto above = box.y - listGap;

    auto opensDown = wanted <= below || below >= above;
    auto room = std::max(0.f, opensDown ? below : above);
    auto height = std::min(wanted, room);

    return {box.x,
            opensDown ? box.bottom() + listGap : box.y - listGap - height,
            box.w,
            height};
}

float ComboBox::Popup::maximumScroll() const
{
    auto visibleHeight = getListBounds().h - listPadding * 2.f;
    auto content = (float) owner.getNumItems() * getRowHeight();

    return std::max(0.f, content - visibleHeight);
}

void ComboBox::Popup::setScrollPosition(float newOffset)
{
    auto clamped = std::clamp(newOffset, 0.f, maximumScroll());

    if (clamped == scrollOffset)
        return;

    scrollOffset = clamped;
    repaint();
}

int ComboBox::Popup::rowAt(Point position) const
{
    auto rows = getListBounds().inset(listPadding);
    auto rowHeight = getRowHeight();

    if (rowHeight <= 0.f || !rows.contains(position))
        return -1;

    auto row = (int) std::floor((position.y - rows.y + scrollOffset) / rowHeight);

    return row >= 0 && row < owner.getNumItems() ? row : -1;
}

void ComboBox::Popup::setHighlightedRow(int row)
{
    if (highlighted != row)
    {
        highlighted = row;
        repaint();
    }

    if (row < 0)
        return;

    auto rowHeight = getRowHeight();
    auto top = (float) row * rowHeight;
    auto lowest = top + rowHeight - (getListBounds().h - listPadding * 2.f);

    setScrollPosition(lowest > top ? top : std::clamp(scrollOffset, lowest, top));
}

void ComboBox::Popup::moveHighlight(int delta)
{
    auto count = owner.getNumItems();

    if (count == 0)
        return;

    auto from = highlighted >= 0 ? highlighted : owner.getSelectedIndex();

    setHighlightedRow(std::clamp(from + delta, 0, count - 1));
}

void ComboBox::Popup::mouseDown(const MouseEvent& event)
{
    auto row = rowAt(event.position);

    // Both paths destroy this object; each is the last thing its branch does.
    auto& box = owner;

    if (row < 0)
    {
        box.hidePopup();
        return;
    }

    box.itemChosen(row);
}

void ComboBox::Popup::mouseMove(const MouseEvent& event)
{
    setHighlightedRow(rowAt(event.position));
}

void ComboBox::Popup::mouseExit(const MouseEvent&)
{
    setHighlightedRow(-1);
}

bool ComboBox::Popup::mouseWheelMove(const MouseEvent& event)
{
    if (maximumScroll() <= 0.f)
        return false;

    auto step = event.preciseWheel ? event.wheelDelta.y : event.wheelDelta.y * 40.f;

    setScrollPosition(scrollOffset - step);

    return true;
}

void ComboBox::Popup::paint(Graphics& g)
{
    g.paintOver();

    const auto& theme = owner.getHostTheme();

    auto list = getListBounds();
    auto rowHeight = getRowHeight();
    auto corner = theme.get(ThemeKeys::comboBoxCorner);

    g.setColour(theme.get(ThemeKeys::panel));
    g.fillRoundedRect(list, corner);

    g.setColour(theme.get(ThemeKeys::outline));
    g.drawRoundedRect(list, corner);

    auto rows = list.inset(listPadding);

    auto scope = Graphics::ScopedState {g};
    g.reduceClipRegion(rows);

    for (auto index = 0; index < owner.getNumItems(); ++index)
    {
        auto row = Rect {rows.x,
                         rows.y + (float) index * rowHeight - scrollOffset,
                         rows.w,
                         rowHeight};

        if (row.bottom() < rows.y || row.y > rows.bottom())
            continue;

        if (index == highlighted)
        {
            g.setColour(owner.accent ? owner.accent->withAlpha(0.35f)
                                     : theme.get(ThemeKeys::comboBoxHighlight,
                                                 theme.get(ThemeKeys::accentDim)));
            g.fillRoundedRect(row, 3.f);
        }

        g.setColour(theme.get(index == owner.getSelectedIndex()
                                  ? ThemeKeys::text
                                  : ThemeKeys::dimText));
        g.drawText(owner.getItemText(index),
                   row.inset(textInset - listPadding, 0.f));
    }
}

int ComboBox::getNumItems() const
{
    return items.size();
}

int ComboBox::getSelectedIndex() const
{
    return selectedIndex;
}

bool ComboBox::isPopupOpen() const
{
    return popup.has_value();
}

int ComboBox::Popup::getHighlightedRow() const
{
    return highlighted;
}

bool ComboBox::Popup::hitTest(Point) const
{
    return true;
}
} // namespace eacp::UI
