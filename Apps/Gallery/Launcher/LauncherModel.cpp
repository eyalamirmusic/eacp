#include "LauncherModel.h"

#include <algorithm>

namespace eacp::Gallery
{
namespace
{
bool isDemoRow(const Vector<LauncherRow>& rows, int row)
{
    return row >= 0 && row < rows.size() && !rows[row].isHeading();
}

int firstDemoRowFrom(const Vector<LauncherRow>& rows, int row, int step)
{
    for (; row >= 0 && row < rows.size(); row += step)
        if (isDemoRow(rows, row))
            return row;

    return -1;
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

int nearestDemoRow(const Vector<LauncherRow>& rows, int row, int step)
{
    if (rows.empty())
        return -1;

    row = std::clamp(row, 0, rows.size() - 1);

    if (auto found = firstDemoRowFrom(rows, row, step); found >= 0)
        return found;

    return firstDemoRowFrom(rows, row, -step);
}

std::string_view kindText(DemoKind kind)
{
    return kind == DemoKind::Console ? "console" : "window";
}
} // namespace eacp::Gallery
