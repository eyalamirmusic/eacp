#include "LauncherView.h"

#include <eacp/Core/Platform/Platform.h>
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

constexpr auto searchHeight = 28.f;
constexpr auto searchGap = 8.f;
constexpr auto disclosureSize = 4.f;
constexpr auto disclosureThickness = 1.5f;

std::string summaryText(const LauncherList& entries)
{
    if (entries.isSearching())
        return Strings::concat(
            entries.getNumMatches(), " of ", plural(entries.getNumDemos(), "demo"));

    return Strings::concat(plural(entries.getNumDemos(), "demo"),
                           " in ",
                           plural(entries.getNumModules(), "module"));
}

int countDemosIn(Span<const Demo> demos, std::string_view module)
{
    auto isInModule = [module](const Demo& demo) { return demo.module == module; };
    return demos.countIf(isInModule);
}

void drawDisclosure(UI::Graphics& g, UI::Point centre, bool expanded)
{
    auto full = disclosureSize;
    auto half = disclosureSize * 0.5f;
    auto x = centre.x;
    auto y = centre.y;

    if (expanded)
    {
        g.drawLine({x - full, y - half}, {x, y + half}, disclosureThickness);
        g.drawLine({x, y + half}, {x + full, y - half}, disclosureThickness);
        return;
    }

    g.drawLine({x - half, y - full}, {x + half, y}, disclosureThickness);
    g.drawLine({x + half, y}, {x - half, y + full}, disclosureThickness);
}

std::string kindDescription(const Demo& demo)
{
    auto opens = demo.kind == DemoKind::Console ? "prints to a console window"
                                                : "opens a window of its own";

    if constexpr (Platform::isWeb())
        opens = "opens in this page";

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
    : demos(demosToShow)
    , entries(demosToShow)
{
    title.setFontStyle(UI::FontStyle::Bold);
    title.setFontSize(18.f);
    summary.setThemeColour(UI::ThemeKeys::dimText);
    summary.setJustification(UI::Justification::Right);

    search.setPlaceholder("Search demos");
    search.onTextChange = [this](const std::string& text) { setQuery(text); };
    search.onReturnKey = [this](const std::string&) { launchSelected(); };
    search.onEscapeKey = [this] { search.setText({}, true); };

    list.setModel(this);
    list.setRowHeight(launcherRowHeight);

    demoName.setFontStyle(UI::FontStyle::Bold);
    demoName.setFontSize(20.f);
    demoKind.setThemeColour(UI::ThemeKeys::dimText);
    status.setThemeColour(UI::ThemeKeys::dimText);

    launchButton.onClick = [this] { launchSelected(); };

    addChildren({title,
                 summary,
                 search,
                 list,
                 demoName,
                 demoKind,
                 description,
                 status,
                 launchButton});

    showRows({});
}

void LauncherView::setDemos(Span<const Demo> demosToShow)
{
    demos = demosToShow;
    entries = LauncherList(demosToShow);
    entries.setQuery(search.getText());
    showRows({});
}

const Vector<LauncherRow>& LauncherView::getRows() const
{
    return entries.getRows();
}

const LauncherList& LauncherView::getList() const
{
    return entries;
}

const LauncherRow* LauncherView::getSelectedRow() const
{
    auto row = list.getSelectedRow();
    const auto& rows = getRows();

    if (row < 0 || row >= rows.size())
        return nullptr;

    return &rows[row];
}

const Demo* LauncherView::getSelectedDemo() const
{
    auto* row = getSelectedRow();
    return row != nullptr ? row->demo : nullptr;
}

const std::string& LauncherView::getSummary() const
{
    return summary.getText();
}

bool LauncherView::selectDemo(std::string_view name)
{
    auto isNamed = [name](const Demo& demo) { return demo.name == name; };
    auto* demo = demos.findIf(isNamed);

    if (demo == nullptr)
        return false;

    if (entries.findDemo(*demo) < 0 && entries.isSearching())
    {
        search.setText({});
        entries.setQuery({});
    }

    entries.setExpanded(demo->module, true);

    auto row = LauncherRow {demo->module, demo};
    showRows(row);
    list.scrollToRow(entries.findDemo(*demo));
    return true;
}

void LauncherView::setQuery(std::string_view query)
{
    auto* demo = getSelectedDemo();
    auto kept = demo != nullptr ? LauncherRow {demo->module, demo} : LauncherRow {};
    entries.setQuery(query);
    showRows(kept);
}

void LauncherView::toggleModule(std::string_view module)
{
    entries.toggle(module);
    showRows(LauncherRow {module});
}

void LauncherView::showRows(const LauncherRow& rowToKeep)
{
    const auto& rows = getRows();
    auto isKept = [&rowToKeep](const LauncherRow& row)
    { return row.module == rowToKeep.module && row.demo == rowToKeep.demo; };
    auto isDemo = [](const LauncherRow& row) { return !row.isHeading(); };

    auto row = rows.getIndexIf(isKept);

    if (row < 0 && entries.isSearching())
        row = rows.getIndexIf(isDemo);

    if (row < 0 && !rows.empty())
        row = 0;

    list.updateContent();
    list.setSelectedRow(row);
    summary.setText(summaryText(entries));
    showDetails();
    list.repaint();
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
    auto* row = getSelectedRow();
    auto* demo = getSelectedDemo();
    launchButton.setVisible(demo != nullptr);

    if (row != nullptr && row->isHeading())
    {
        showModuleDetails(row->module);
        return;
    }

    if (demo == nullptr)
    {
        demoName.setText(entries.isSearching() ? "No demos match"
                                               : "No demos built");
        demoKind.setText({});
        description.setText({});
        return;
    }

    demoName.setText(std::string {demo->name});
    demoKind.setText(kindDescription(*demo));
    description.setText(std::string {demo->description});
}

void LauncherView::showModuleDetails(std::string_view module)
{
    demoName.setText(std::string {module});
    demoKind.setText(plural(countDemosIn(demos, module), "demo"));

    if (entries.isSearching())
        description.setText("Showing the demos that match the search.");
    else if (entries.isExpanded(module))
        description.setText("Click the heading to hide its demos.");
    else
        description.setText("Click the heading to show its demos.");
}

void LauncherView::resized()
{
    auto area = getLocalBounds().inset(launcherPadding);
    auto header = area.removeFromTop(launcherHeaderHeight);

    summary.setBounds(header.removeFromRight(header.w * 0.5f));
    title.setBounds(header);

    area.removeFromTop(10.f);
    auto listArea = area.removeFromLeft(launcherListWidth);
    search.setBounds(listArea.removeFromTop(searchHeight));
    listArea.removeFromTop(searchGap);
    list.setBounds(listArea);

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
    return getRows().size();
}

void LauncherView::paintRow(UI::Graphics& g,
                            int row,
                            const UI::Rect& rowBounds,
                            bool selected)
{
    const auto& rows = getRows();

    if (row < 0 || row >= rows.size())
        return;

    if (rows[row].isHeading())
        paintHeading(g, rows[row], rowBounds, selected);
    else
        paintDemo(g, rows[row], rowBounds, selected);
}

void LauncherView::paintHeading(UI::Graphics& g,
                                const LauncherRow& row,
                                const UI::Rect& rowBounds,
                                bool selected)
{
    const auto& theme = getHostTheme();

    g.setColour(
        theme.get(selected ? UI::ThemeKeys::accentDim : UI::ThemeKeys::panel));
    g.fillRect(rowBounds);

    g.setColour(theme.get(UI::ThemeKeys::dimText));

    auto disclosureCentre =
        UI::Point {rowBounds.x + 14.f, rowBounds.y + rowBounds.h * 0.5f};
    drawDisclosure(g, disclosureCentre, entries.isExpanded(row.module));

    auto text = rowBounds.inset(26.f, 0.f);
    auto count = Strings::toString(countDemosIn(demos, row.module));

    g.setFontStyle(UI::FontStyle::Bold);
    g.drawText(Strings::toUpper(std::string {row.module}), text);

    g.setFontStyle(UI::FontStyle::Regular);
    g.drawText(count, rowBounds.inset(10.f, 0.f), UI::Justification::Right);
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

void LauncherView::selectedRowChanged(int)
{
    showDetails();
}

void LauncherView::rowClicked(int row, const UI::MouseEvent&)
{
    const auto& rows = getRows();

    if (row >= 0 && row < rows.size() && rows[row].isHeading())
        toggleModule(rows[row].module);
}

void LauncherView::rowDoubleClicked(int row)
{
    const auto& rows = getRows();

    if (row >= 0 && row < rows.size() && !rows[row].isHeading())
        launchSelected();
}
} // namespace eacp::Gallery
