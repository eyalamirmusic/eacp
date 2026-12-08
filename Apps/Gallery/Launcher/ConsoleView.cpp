#include "ConsoleView.h"

#include <eacp/Core/Utils/Strings.h>

#include <algorithm>
#include <limits>

namespace eacp::Gallery
{
namespace
{
constexpr auto consolePadding = 12.f;
constexpr auto consoleHeaderHeight = 28.f;
constexpr auto consoleRowHeight = 18.f;
constexpr auto stopButtonWidth = 72.f;

constexpr auto runningColour = UI::Color {0.55f, 0.75f, 1.f, 1.f};
constexpr auto successColour = UI::Color {0.45f, 0.85f, 0.55f, 1.f};
constexpr auto failureColour = UI::Color {1.f, 0.55f, 0.5f, 1.f};

// Tabs drawn as spaces and a CRLF's CR dropped, so Windows output and aligned
// columns read as they did in a terminal.
std::string displayable(std::string_view line)
{
    if (line.ends_with('\r'))
        line.remove_suffix(1);

    auto text = std::string {};

    for (auto c: line)
    {
        if (c == '\t')
            text.append(4, ' ');
        else
            text.push_back(c);
    }

    return Strings::sanitizeUtf8(text);
}
} // namespace

ConsoleView::ConsoleView(std::string demoName)
    : title(std::move(demoName))
{
    title.setFontStyle(UI::FontStyle::Bold);
    title.setFontSize(15.f);
    status.setJustification(UI::Justification::Right);

    list.setModel(this);
    list.setRowHeight(consoleRowHeight);

    stopButton.onClick = [this] { onStop(); };

    addChildren({title, status, list, stopButton});
    setStatus("running", runningColour);
}

void ConsoleView::append(std::string_view chunk)
{
    updateFollowing();
    unfinished.append(chunk);

    auto rest = std::string_view {unfinished};
    auto consumed = std::size_t {0};

    while (true)
    {
        auto end = rest.find('\n');

        if (end == std::string_view::npos)
            break;

        addLine(rest.substr(0, end));
        rest.remove_prefix(end + 1);
        consumed += end + 1;
    }

    unfinished.erase(0, consumed);
    list.updateContent();
    scrollToEndIfFollowing();
    list.repaint();
}

void ConsoleView::addLine(std::string_view line)
{
    lines.add(displayable(line));
}

// Following the end unless scrolled back from it. A list not laid out yet has
// no end to be at, so it keeps the answer it had.
void ConsoleView::updateFollowing()
{
    auto visibleHeight = list.getRowArea().h;

    if (visibleHeight <= 0.f)
        return;

    auto end =
        std::max(0.f, (float) list.getNumRows() * consoleRowHeight - visibleHeight);
    following = list.getScrollPosition() >= end - consoleRowHeight;
}

void ConsoleView::scrollToEndIfFollowing()
{
    if (following)
        list.setScrollPosition(std::numeric_limits<float>::max());
}

void ConsoleView::showExit(int exitCode)
{
    stopButton.setVisible(false);
    setStatus(Strings::concat("exited with code ", exitCode),
              exitCode == 0 ? successColour : failureColour);
}

void ConsoleView::showLaunchFailure()
{
    stopButton.setVisible(false);
    setStatus("could not start", failureColour);
}

Vector<std::string> ConsoleView::getLines() const
{
    auto all = lines;

    if (!unfinished.empty())
        all.add(displayable(unfinished));

    return all;
}

const std::string& ConsoleView::getStatus() const
{
    return status.getText();
}

void ConsoleView::setStatus(std::string text, const UI::Color& colour)
{
    status.setText(std::move(text));
    status.setColour(colour);
    resized();
}

void ConsoleView::resized()
{
    updateFollowing();

    auto area = getLocalBounds().inset(consolePadding);
    auto header = area.removeFromTop(consoleHeaderHeight);

    if (stopButton.isVisible())
        stopButton.setBounds(header.removeFromRight(stopButtonWidth));

    status.setBounds(header.removeFromRight(header.w * 0.5f).inset(8.f, 0.f));
    title.setBounds(header);

    area.removeFromTop(8.f);
    list.setBounds(area);
    scrollToEndIfFollowing();
}

int ConsoleView::getNumRows()
{
    return lines.size() + (unfinished.empty() ? 0 : 1);
}

void ConsoleView::paintRow(UI::Graphics& g,
                           int row,
                           const UI::Rect& rowBounds,
                           bool selected)
{
    const auto& theme = getHostTheme();

    if (selected)
    {
        g.setColour(theme.get(UI::ThemeKeys::accentDim));
        g.fillRect(rowBounds);
    }

    auto text = row < lines.size() ? lines[row] : displayable(unfinished);

    g.setFont(UI::Font {});
    g.setFontSize(12.f);
    g.setColour(theme.get(UI::ThemeKeys::text));
    g.drawText(text, rowBounds.inset(8.f, 0.f));
}
} // namespace eacp::Gallery
