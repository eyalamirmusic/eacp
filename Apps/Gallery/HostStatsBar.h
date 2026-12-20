#pragma once

#include <eacp/Core/Threads/AsyncScope.h>
#include <eacp/UI/UI.h>

#include <functional>
#include <string>

namespace eacp::Gallery
{
// A line of figures about the host's last frame, for a demo's footer.
//
// The figures are read at paint time rather than pushed in, because a repaint
// asked for from inside the frame that produced them is folded into that frame
// and lost. So when the line changes it posts one more repaint to the loop,
// which lands after the frame: the line catches up with the frame before it and
// stops asking once the figures settle.
struct HostStatsBar final : UI::Component
{
    void paint(UI::Graphics& g) override;

    // The line for this frame, from the host's figures.
    std::function<std::string(const UI::ComponentHost&)> describe =
        [](const UI::ComponentHost&) { return std::string {}; };

    // Drawn in the text colour instead of the dim one when this says so.
    std::function<bool(const UI::ComponentHost&)> highlight =
        [](const UI::ComponentHost&) { return false; };

    UI::Justification justification = UI::Justification::Right;

    // LOG every new line as well as drawing it.
    bool logChanges = false;

private:
    std::string lastPainted;
    Threads::AsyncScope scope;
};
} // namespace eacp::Gallery
