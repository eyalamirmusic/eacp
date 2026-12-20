#include "LauncherModel.h"

#include <eacp/Core/Utils/Strings.h>

namespace eacp::Gallery
{
namespace
{
bool containsIgnoringCase(std::string_view text, std::string_view lowerPart)
{
    return Strings::contains(Strings::toLower(text), lowerPart);
}
} // namespace

Vector<LauncherRow> groupByModule(Span<const Demo> demos)
{
    auto modules = Vector<std::string_view> {};

    for (auto& demo: demos)
        modules.addIfNotThere(demo.module);

    auto rows = Vector<LauncherRow> {};

    for (auto module: modules)
    {
        rows.add(LauncherRow {module});

        for (auto& demo: demos)
            if (demo.module == module)
                rows.add(LauncherRow {module, &demo});
    }

    return rows;
}

bool demoMatches(const Demo& demo, std::string_view query)
{
    auto lowerQuery = Strings::toLower(Strings::trimmedView(query));

    return containsIgnoringCase(demo.name, lowerQuery)
           || containsIgnoringCase(demo.module, lowerQuery)
           || containsIgnoringCase(demo.description, lowerQuery);
}

LauncherList::LauncherList(Span<const Demo> demosToShow)
    : allRows(groupByModule(demosToShow))
{
    rebuild();
}

const Vector<LauncherRow>& LauncherList::getRows() const
{
    return rows;
}

void LauncherList::setQuery(std::string_view newQuery)
{
    query = std::string {newQuery};
    rebuild();
}

const std::string& LauncherList::getQuery() const
{
    return query;
}

bool LauncherList::isSearching() const
{
    return !Strings::trimmedView(query).empty();
}

bool LauncherList::isExpanded(std::string_view module) const
{
    return isSearching() || expanded.contains(module);
}

void LauncherList::setExpanded(std::string_view module, bool shouldBeExpanded)
{
    if (isSearching())
        return;

    if (shouldBeExpanded)
        expanded.addIfNotThere(module);
    else
        expanded.removeAllMatches(module);

    rebuild();
}

void LauncherList::toggle(std::string_view module)
{
    setExpanded(module, !isExpanded(module));
}

int LauncherList::getNumDemos() const
{
    return allRows.countIf([](const LauncherRow& row) { return !row.isHeading(); });
}

int LauncherList::getNumModules() const
{
    return allRows.size() - getNumDemos();
}

int LauncherList::getNumMatches() const
{
    return numMatches;
}

int LauncherList::findHeading(std::string_view module) const
{
    auto isModuleHeading = [module](const LauncherRow& row)
    { return row.isHeading() && row.module == module; };

    return rows.getIndexIf(isModuleHeading);
}

int LauncherList::findDemo(const Demo& demo) const
{
    auto isDemo = [&demo](const LauncherRow& row) { return row.demo == &demo; };
    return rows.getIndexIf(isDemo);
}

void LauncherList::rebuild()
{
    rows.clear();
    numMatches = 0;

    auto searching = isSearching();
    auto heading = LauncherRow {};

    for (auto& row: allRows)
    {
        if (row.isHeading())
        {
            heading = row;

            if (!searching)
                rows.add(row);

            continue;
        }

        if (!demoMatches(*row.demo, query))
            continue;

        ++numMatches;

        if (searching && findHeading(row.module) < 0)
            rows.add(heading);

        if (isExpanded(row.module))
            rows.add(row);
    }
}

std::string_view kindText(DemoKind kind)
{
    return kind == DemoKind::Console ? "console" : "window";
}
} // namespace eacp::Gallery
