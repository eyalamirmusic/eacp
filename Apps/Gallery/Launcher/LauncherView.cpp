#include "LauncherView.h"

#include <eacp/Core/Utils/Strings.h>

namespace eacp::Gallery
{
namespace
{
constexpr auto launcherPadding = 16.f;
constexpr auto launcherHeaderHeight = 30.f;
constexpr auto launcherListWidth = 280.f;
constexpr auto launcherRowHeight = 26.f;
constexpr auto launchButtonWidth = 110.f;
constexpr auto launchButtonHeight = 32.f;

std::string plural(int count, std::string_view noun)
{
    return Strings::concat(count, " ", noun, count == 1 ? "" : "s");
}

std::string summaryText(const Vector<LauncherRow>& rows)
{
    auto modules = 0;
    auto demos = 0;

    for (auto& row: rows)
        ++(row.isHeading() ? modules : demos);

    return Strings::concat(plural(demos, "demo"), " in ", plural(modules, "module"));
}

std::string kindDescription(const Demo& demo)
{
    auto opens = demo.kind == DemoKind::Console ? "prints to a console window"
                                                : "opens a window of its own";
    return Strings::concat(demo.module, "  ·  ", opens);
}

Vector<std::string> wordsOf(std::string_view text)
{
    auto words = Strings::split(text, ' ');
    words.eraseIf([](const std::string& word) { return word.empty(); });
    return words;
}
} // namespace

void WrappedText::setText(std::string newText)
{
    text = std::move(newText);
    repaint();
}

void WrappedText::paint(UI::Graphics& g)
{
    g.setColour(getHostTheme().get(UI::ThemeKeys::text));

    auto width = getLocalBounds().w;
    auto lineHeight = g.lineHeight();
    auto baseline = g.ascent();
    auto line = std::string {};

    auto flush = [&]
    {
        g.drawText(line, {0.f, baseline});
        baseline += lineHeight;
        line.clear();
    };

    for (auto& word: wordsOf(text))
    {
        auto candidate = line.empty() ? word : Strings::concat(line, " ", word);

        if (!line.empty() && g.measureText(candidate) > width)
        {
            flush();
            candidate = word;
        }

        line = std::move(candidate);
    }

    if (!line.empty())
        flush();
}

LauncherView::LauncherView(Span<const Demo> demosToShow)
    : rows(groupByModule(demosToShow))
{
    title.setFontStyle(UI::FontStyle::Bold);
    title.setFontSize(18.f);
    summary.setThemeColour(UI::ThemeKeys::dimText);
    summary.setJustification(UI::Justification::Right);
    summary.setText(summaryText(rows));

    list.setModel(this);
    list.setRowHeight(launcherRowHeight);

    demoName.setFontStyle(UI::FontStyle::Bold);
    demoName.setFontSize(20.f);
    demoKind.setThemeColour(UI::ThemeKeys::dimText);
    status.setThemeColour(UI::ThemeKeys::dimText);

    launchButton.onClick = [this] { launchSelected(); };

    addChildren({title,
                 summary,
                 list,
                 demoName,
                 demoKind,
                 description,
                 status,
                 launchButton});

    list.setSelectedRow(nearestDemoRow(rows, 0, 1));
    lastSelectedRow = list.getSelectedRow();
    showDetails();
}

const Vector<LauncherRow>& LauncherView::getRows() const
{
    return rows;
}

const Demo* LauncherView::getSelectedDemo() const
{
    auto row = list.getSelectedRow();

    if (row < 0 || row >= rows.size())
        return nullptr;

    return rows[row].demo;
}

bool LauncherView::selectDemo(std::string_view name)
{
    for (auto row = 0; row < rows.size(); ++row)
    {
        if (!rows[row].isHeading() && rows[row].demo->name == name)
        {
            list.setSelectedRow(row);
            list.scrollToRow(row);
            lastSelectedRow = row;
            showDetails();
            return true;
        }
    }

    return false;
}

void LauncherView::launchSelected()
{
    if (auto* demo = getSelectedDemo())
        onLaunch(*demo);
}

void LauncherView::setStatus(std::string text)
{
    status.setText(std::move(text));
}

const std::string& LauncherView::getStatus() const
{
    return status.getText();
}

void LauncherView::showDetails()
{
    auto* demo = getSelectedDemo();
    launchButton.setVisible(demo != nullptr);

    if (demo == nullptr)
    {
        demoName.setText("No demos built");
        demoKind.setText({});
        description.setText({});
        return;
    }

    demoName.setText(std::string {demo->name});
    demoKind.setText(kindDescription(*demo));
    description.setText(std::string {demo->description});
}

void LauncherView::resized()
{
    auto area = getLocalBounds().inset(launcherPadding);
    auto header = area.removeFromTop(launcherHeaderHeight);

    summary.setBounds(header.removeFromRight(header.w * 0.5f));
    title.setBounds(header);

    area.removeFromTop(10.f);
    list.setBounds(area.removeFromLeft(launcherListWidth));

    auto details = area.inset(launcherPadding + 4.f, 0.f);
    auto footer = details.removeFromBottom(launchButtonHeight);

    launchButton.setBounds(footer.removeFromRight(launchButtonWidth));
    status.setBounds(footer.inset(0.f, 4.f));

    demoName.setBounds(details.removeFromTop(30.f));
    demoKind.setBounds(details.removeFromTop(22.f));
    details.removeFromTop(14.f);
    description.setBounds(details);
}

int LauncherView::getNumRows()
{
    return rows.size();
}

void LauncherView::paintRow(UI::Graphics& g,
                            int row,
                            const UI::Rect& rowBounds,
                            bool selected)
{
    if (row < 0 || row >= rows.size())
        return;

    if (rows[row].isHeading())
        paintHeading(g, rows[row], rowBounds);
    else
        paintDemo(g, rows[row], rowBounds, selected);
}

void LauncherView::paintHeading(UI::Graphics& g,
                                const LauncherRow& row,
                                const UI::Rect& rowBounds)
{
    const auto& theme = getHostTheme();

    g.setColour(theme.get(UI::ThemeKeys::panel));
    g.fillRect(rowBounds);

    g.setFontStyle(UI::FontStyle::Bold);
    g.setColour(theme.get(UI::ThemeKeys::dimText));
    g.drawText(Strings::toUpper(std::string {row.module}),
               rowBounds.inset(10.f, 0.f));
}

void LauncherView::paintDemo(UI::Graphics& g,
                             const LauncherRow& row,
                             const UI::Rect& rowBounds,
                             bool selected)
{
    const auto& theme = getHostTheme();

    if (selected)
    {
        g.setColour(theme.get(UI::ThemeKeys::accentDim));
        g.fillRect(rowBounds);
    }

    auto text = rowBounds.inset(20.f, 0.f);

    g.setFontStyle(UI::FontStyle::Regular);
    g.setColour(theme.get(UI::ThemeKeys::text));
    g.drawText(row.demo->name, text);

    if (row.demo->kind != DemoKind::Console)
        return;

    g.setColour(theme.get(UI::ThemeKeys::dimText));
    g.drawText(kindText(row.demo->kind), text, UI::Justification::Right);
}

void LauncherView::selectedRowChanged(int row)
{
    if (row >= 0 && row < rows.size() && rows[row].isHeading())
    {
        auto step = row >= lastSelectedRow ? 1 : -1;
        row = nearestDemoRow(rows, row, step);
        list.setSelectedRow(row);
    }

    lastSelectedRow = row;
    showDetails();
}

void LauncherView::rowDoubleClicked(int row)
{
    if (row >= 0 && row < rows.size() && !rows[row].isHeading())
        launchSelected();
}
} // namespace eacp::Gallery
