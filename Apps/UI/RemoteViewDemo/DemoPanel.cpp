#include "DemoPanel.h"

#include <cmath>

namespace RemoteViewDemoDemo
{
namespace
{
constexpr auto padding = 12.f;
constexpr auto rowGap = 10.f;
constexpr auto controlHeight = 28.f;
constexpr auto sweepsPerSecond = 0.5f;
constexpr auto listRowCount = 200;
} // namespace

void Sweep::paint(UI::Graphics& g)
{
    const auto& theme = getHostTheme();
    const auto area = getLocalBounds();
    const auto side = area.h;

    g.setColour(theme.get(UI::ThemeKeys::panel));
    g.fillRoundedRect(area, side * 0.5f);

    g.setColour(theme.get(UI::ThemeKeys::accent));
    g.fillRoundedRect({progress * (area.w - side), 0.f, side, side}, side * 0.5f);
}

void Sweep::resized()
{
    startAnimating();
}

bool Sweep::advanceAnimation(double seconds)
{
    progress = std::fmod(progress + (float) seconds * sweepsPerSecond, 1.f);
    repaint();
    return true;
}

HoverPad::HoverPad()
{
    setInterceptsMouseClicks(true);
    setMouseCursor(eacp::Graphics::MouseCursor::Crosshair);
}

void HoverPad::paint(UI::Graphics& g)
{
    const auto& theme = getHostTheme();
    const auto area = getLocalBounds();

    g.setColour(
        theme.get(isMouseOver() ? UI::ThemeKeys::hover : UI::ThemeKeys::panel));
    g.fillRoundedRect(area, 6.f);

    g.setColour(theme.get(UI::ThemeKeys::dimText));

    if (!isMouseOver())
    {
        g.drawText("Hover here", area, UI::Justification::Centred);
        return;
    }

    g.drawText(Strings::format("{:.0f}, {:.0f}", pointer.x, pointer.y),
               area,
               UI::Justification::Centred);

    g.setColour(theme.get(UI::ThemeKeys::accent));
    g.fillRect({pointer.x, 0.f, 1.f, area.h});
    g.fillRect({0.f, pointer.y, area.w, 1.f});
}

void HoverPad::mouseEnter(const UI::MouseEvent& event)
{
    mouseMove(event);
}

void HoverPad::mouseExit(const UI::MouseEvent&)
{
    repaint();
}

void HoverPad::mouseMove(const UI::MouseEvent& event)
{
    pointer = event.position;
    repaint();
}

int Rows::getNumRows()
{
    return listRowCount;
}

void Rows::paintRow(UI::Graphics& g, int row, const UI::Rect& bounds, bool selected)
{
    const auto& theme = UI::defaultTheme();

    if (selected || row % 2 == 1)
    {
        g.setColour(
            theme.get(selected ? UI::ThemeKeys::accentDim : UI::ThemeKeys::panel));
        g.fillRect(bounds);
    }

    g.setColour(theme.get(UI::ThemeKeys::text));
    g.drawText(Strings::format("Row {}", row + 1), bounds.inset(8.f, 0.f));
}

DemoPanel::DemoPanel()
{
    button.onClick = [this]
    {
        ++clicks;
        showClicks();
    };

    level.onValueChange = [this](float) { showLevel(); };
    level.setDefaultValue(0.4f);
    level.setValue(0.4f);
    levelText.setJustification(UI::Justification::Right);

    field.setPlaceholder("Type here");

    list.setModel(&rows);
    list.setRowHeight(22.f);

    showClicks();
    showLevel();

    addChildren({button, clickCount, level, levelText, field, pad, sweep, list});
}

void DemoPanel::showClicks()
{
    clickCount.setText(Strings::format("Clicked {} times", clicks));
}

void DemoPanel::showLevel()
{
    levelText.setText(Strings::format("{}%", std::lround(level.getValue() * 100.f)));
}

void DemoPanel::paint(UI::Graphics& g)
{
    g.setColour(getHostTheme().get(UI::ThemeKeys::background));
    g.fillRect(getLocalBounds());
}

void DemoPanel::resized()
{
    auto area = getLocalBounds().inset(padding);

    auto buttons = area.removeFromTop(controlHeight);
    button.setBounds(buttons.removeFromLeft(100.f));
    buttons.removeFromLeft(rowGap);
    clickCount.setBounds(buttons);

    area.removeFromTop(rowGap);

    auto levels = area.removeFromTop(22.f);
    levelText.setBounds(levels.removeFromRight(44.f));
    level.setBounds(levels);

    area.removeFromTop(rowGap);
    field.setBounds(area.removeFromTop(controlHeight));

    area.removeFromTop(rowGap);
    pad.setBounds(area.removeFromTop(64.f));

    area.removeFromTop(rowGap);
    sweep.setBounds(area.removeFromTop(10.f));

    area.removeFromTop(rowGap);
    list.setBounds(area);
}
} // namespace RemoteViewDemoDemo
