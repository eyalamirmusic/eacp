#pragma once

#include <eacp/Graphics/Graphics.h>

#include <functional>
#include <string>

namespace eacp::Gallery
{
struct DemoButtonColors
{
    Graphics::Color normal = Graphics::Color::white(0.11f);
    Graphics::Color hovered = Graphics::Color::white(0.18f);
    Graphics::Color pressed = Graphics::Color::white(0.24f);
    Graphics::Color selected {0.24f, 0.42f, 0.70f, 1.f};
    Graphics::Color text = Graphics::Color::white(0.85f);
    Graphics::Color selectedText = Graphics::Color::white(0.98f);
};

// A plain View push button for demos that are not component trees: a rounded
// fill that follows hover, press and selection, a line of text, and onClick
// on a release inside it. Needs the 2D tier (EACP_HAS_CONTEXT).
struct DemoButton final : Graphics::View
{
    DemoButton();

    void setText(std::string newText);
    void setSelected(bool shouldBeSelected);
    void setColors(const DemoButtonColors& newColors);
    void setFontSize(float size);

    void paint(Graphics::Context& g) override;
    void mouseEntered(const Graphics::MouseEvent&) override;
    void mouseExited(const Graphics::MouseEvent&) override;
    void mouseDown(const Graphics::MouseEvent&) override;
    void mouseUp(const Graphics::MouseEvent& event) override;

    std::function<void()> onClick = [] {};

private:
    static Graphics::FontOptions fontOptions(float size);
    Graphics::Color fillColor() const;

    std::string text;
    DemoButtonColors colors;
    Graphics::Font font {fontOptions(13.f)};
    bool hovered = false;
    bool pressed = false;
    bool selected = false;
};
} // namespace eacp::Gallery
