#pragma once

#include <eacp/Core/Utils/Common.h>

namespace eacp::GPU
{
// WindowNotVisible stops the display link; ViewHidden only skips its ticks.
enum class ViewVisibility
{
    Visible,
    WindowNotVisible,
    ViewHidden
};

struct ViewVisibilityFacts
{
    bool headless = false;
    bool hasWindow = false;
    bool viewHidden = false;
    bool windowOnScreen = false;
    bool windowMinimised = false;
    bool windowHasBeenOnScreen = false;
};

// A window never yet on screen, or no window at all, counts as Visible.
ViewVisibility decideViewVisibility(const ViewVisibilityFacts& facts);

// Runs the display link while continuous rendering is requested and the window
// is visible.
class ContinuousRenderSwitch
{
public:
    ContinuousRenderSwitch(Callback startLinkToUse, Callback stopLinkToUse);

    void setRequested(bool requested);
    void setWindowVisible(bool visible);

    bool isRunning() const;

private:
    void applyChange();

    Callback startLink;
    Callback stopLink;
    bool requested = false;
    bool windowVisible = true;
    bool running = false;
};
} // namespace eacp::GPU
