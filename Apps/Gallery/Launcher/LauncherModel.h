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

// The demo row at `row`, or failing that the nearest one stepping `step` (1 or
// -1) and then the other way: what a selection landing on a heading moves to.
// -1 when there is no demo at all.
int nearestDemoRow(const Vector<LauncherRow>& rows, int row, int step);

// How the launcher names a demo's kind.
std::string_view kindText(DemoKind kind);
} // namespace eacp::Gallery
