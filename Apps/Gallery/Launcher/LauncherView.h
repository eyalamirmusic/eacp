#pragma once

#include "LauncherModel.h"

#include <eacp/UI/Widgets/ListBox.h>
#include <eacp/UI/Widgets/Widgets.h>

#include <functional>
#include <string>

namespace eacp::Gallery
{
// A paragraph broken into lines at the width it is given.
class WrappedText final : public UI::Component
{
public:
    void setText(std::string newText);
    void paint(UI::Graphics& g) override;

private:
    std::string text;
};

// The gallery's front page: every demo in a list under a heading per module, the
// selected one's name, kind and description beside it, and a Launch button,
// which a double-click on a demo does too. What launching means is onLaunch's.
class LauncherView final
    : public UI::Component
    , private UI::ListBoxModel
{
public:
    explicit LauncherView(Span<const Demo> demosToShow);

    const Vector<LauncherRow>& getRows() const;
    const Demo* getSelectedDemo() const;

    // Selects the demo named, or failing that keeps the selection, and returns
    // whether it was found.
    bool selectDemo(std::string_view name);
    void launchSelected();

    // The line under the details: how many demos are running, what happened to
    // the last launch.
    void setStatus(std::string text);
    const std::string& getStatus() const;

    std::function<void(const Demo&)> onLaunch = [](const Demo&) {};

    void resized() override;

private:
    int getNumRows() override;
    void paintRow(UI::Graphics& g,
                  int row,
                  const UI::Rect& rowBounds,
                  bool selected) override;
    void selectedRowChanged(int row) override;
    void rowDoubleClicked(int row) override;

    void paintHeading(UI::Graphics& g,
                      const LauncherRow& row,
                      const UI::Rect& rowBounds);
    void paintDemo(UI::Graphics& g,
                   const LauncherRow& row,
                   const UI::Rect& rowBounds,
                   bool selected);
    void showDetails();

    Vector<LauncherRow> rows;
    int lastSelectedRow = -1;

    UI::Label title {"eacp examples"};
    UI::Label summary;
    UI::ListBox list;
    UI::Label demoName;
    UI::Label demoKind;
    WrappedText description;
    UI::Label status;
    UI::Button launchButton {"Launch"};
};
} // namespace eacp::Gallery
