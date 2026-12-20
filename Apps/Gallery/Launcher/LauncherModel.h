#pragma once

#include "../Demo.h"

namespace eacp::Gallery
{
// One line of the launcher's list: a module's heading, or one of its demos.
struct LauncherRow
{
    std::string_view module;
    const Demo* demo = nullptr;

    bool isHeading() const { return demo == nullptr; }
};

// A heading per module and its demos under it: the modules in the order their
// first demo comes in the table, each module's demos in table order.
Vector<LauncherRow> groupByModule(Span<const Demo> demos);

// Case-insensitive, in the demo's name, module or description. An empty query
// matches every demo.
bool demoMatches(const Demo& demo, std::string_view query);

// The rows the launcher shows: every module's heading, its demos only while it
// is expanded. Modules start collapsed. A non-empty query shows only the
// modules with a matching demo, expanded, and only the matching demos; an
// empty one restores what was expanded before.
class LauncherList
{
public:
    explicit LauncherList(Span<const Demo> demosToShow);

    const Vector<LauncherRow>& getRows() const;

    void setQuery(std::string_view newQuery);
    const std::string& getQuery() const;
    bool isSearching() const;

    // While searching every module shown is expanded, and toggling does nothing.
    bool isExpanded(std::string_view module) const;
    void setExpanded(std::string_view module, bool shouldBeExpanded);
    void toggle(std::string_view module);

    int getNumDemos() const;
    int getNumModules() const;
    int getNumMatches() const;

    // -1 when the row is not shown.
    int findHeading(std::string_view module) const;
    int findDemo(const Demo& demo) const;

private:
    void rebuild();

    Vector<LauncherRow> allRows;
    Vector<LauncherRow> rows;
    Vector<std::string_view> expanded;
    std::string query;
    int numMatches = 0;
};

// How the launcher names a demo's kind.
std::string_view kindText(DemoKind kind);
} // namespace eacp::Gallery
