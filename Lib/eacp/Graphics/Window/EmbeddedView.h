#pragma once

#include "../View/View.h"

namespace eacp::Graphics
{

struct EmbeddedViewOptions
{
    int width = 640;
    int height = 400;
};

// A surface of ours inside a native view a host owns. Fills the host until
// setBounds is first called.
class EmbeddedView
{
public:
    // An NSView*, UIView*, HWND, or an X11 window id in the pointer.
    EmbeddedView(void* hostParentHandle,
                 const EmbeddedViewOptions& optionsToUse = {});
    ~EmbeddedView();

    void setContentView(View& view);

    // Points, y-down from the host's top-left. Stops the automatic sizing for
    // good: the host places the surface from then on.
    void setBounds(const Rect& newBounds);

    constexpr Rect getBounds() const { return bounds; }

    // Resizes about the top-left, keeping the automatic sizing.
    void setSize(int width, int height);

    // Hides the surface itself, keeping the content alive; View::setVisible on
    // the content leaves a Windows child window taking the mouse.
    void setVisible(bool shouldBeVisible);
    constexpr bool isVisible() const { return visible; }

    // 0 follows the platform: the window's DPI on Windows, 1 on Linux.
    // Ignored on macOS and iOS.
    void setPixelsPerPoint(float pixelsPerPoint);

    // An NSView*, UIView*, HWND, or the X11 child window's id.
    void* getHandle();

private:
    Rect bounds;
    bool visible = true;

    struct Native;
    Pimpl<Native> impl;
};

} // namespace eacp::Graphics
