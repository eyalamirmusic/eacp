#pragma once

#include <eacp/UI/Widgets/ListBox.h>
#include <eacp/UI/Widgets/Widgets.h>

#include <string>
#include <string_view>

namespace eacp::Gallery
{
// What a console demo printed, a line a row, followed to the end as it grows
// unless scrolled back, under a heading that says whether the demo is still
// running and how it exited.
class ConsoleView final
    : public UI::Component
    , private UI::ListBoxModel
{
public:
    explicit ConsoleView(std::string demoName);

    // A chunk as the pipe gave it: lines may arrive in pieces, and a line not
    // yet ended is shown as it stands.
    void append(std::string_view chunk);

    void showExit(int exitCode);
    void showLaunchFailure();

    // The lines so far, the unfinished one last.
    Vector<std::string> getLines() const;
    const std::string& getStatus() const;

    std::function<void()> onStop = [] {};

    void resized() override;

private:
    int getNumRows() override;
    void paintRow(UI::Graphics& g,
                  int row,
                  const UI::Rect& rowBounds,
                  bool selected) override;

    void setStatus(std::string text, const UI::Color& colour);
    void updateFollowing();
    void scrollToEndIfFollowing();
    void addLine(std::string_view line);

    Vector<std::string> lines;
    std::string unfinished;
    bool following = true;

    UI::Label title;
    UI::Label status;
    UI::ListBox list;
    UI::Button stopButton {"Stop"};
};
} // namespace eacp::Gallery
