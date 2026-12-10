#include "DemoButton.h"

namespace eacp::Gallery
{
DemoButton::DemoButton()
{
    setHandlesMouseEvents(true);
    setMouseCursor(Graphics::MouseCursor::PointingHand);
}

void DemoButton::setText(std::string newText)
{
    text = std::move(newText);
    repaint();
}

void DemoButton::setSelected(bool shouldBeSelected)
{
    selected = shouldBeSelected;
    repaint();
}

void DemoButton::setColors(const DemoButtonColors& newColors)
{
    colors = newColors;
    repaint();
}

void DemoButton::setFontSize(float size)
{
    font.setFont(fontOptions(size));
    repaint();
}

Graphics::FontOptions DemoButton::fontOptions(float size)
{
    return Graphics::FontOptions().withName("Helvetica-Bold").withSize(size);
}

Graphics::Color DemoButton::fillColor() const
{
    if (pressed)
        return colors.pressed;

    if (selected)
        return colors.selected;

    return hovered ? colors.hovered : colors.normal;
}

void DemoButton::paint(Graphics::Context& g)
{
    auto bounds = getLocalBounds();

    g.setColor(fillColor());
    g.fillRoundedRect(bounds, 8.f);

    g.setColor(selected ? colors.selectedText : colors.text);
    g.drawText(text, {14.f, bounds.h * 0.5f + 4.5f}, font);
}

void DemoButton::mouseEntered(const Graphics::MouseEvent&)
{
    hovered = true;
    repaint();
}

void DemoButton::mouseExited(const Graphics::MouseEvent&)
{
    hovered = false;
    pressed = false;
    repaint();
}

void DemoButton::mouseDown(const Graphics::MouseEvent&)
{
    pressed = true;
    repaint();
}

void DemoButton::mouseUp(const Graphics::MouseEvent& event)
{
    pressed = false;
    repaint();

    if (getLocalBounds().contains(event.pos))
        onClick();
}
} // namespace eacp::Gallery
