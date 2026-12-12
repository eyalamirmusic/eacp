#pragma once

#include "ViewSurfaceBackend-Linux.h"
#include "../Window/LinuxWindowSurface-Linux.h"

#include <string>

// The web half of a presenting view: a <canvas> of its own, absolutely
// positioned over the window's at the view's bounds, as a Wayland subsurface is
// over its toplevel. The window's canvas keeps the input; the view's lets the
// pointer through.

namespace eacp::Graphics
{
struct WebWindowSurface : LinuxWindowSurface
{
    int windowId = 0;

    // "#eacp-canvas-1"; empty while there is no canvas. Never reassigned once
    // set, since nativeSurface.surface points into it.
    std::string canvasSelector;

    // The canvas's width and height attributes: its CSS size times the scale.
    int pixelWidth = 0;
    int pixelHeight = 0;
};

std::unique_ptr<ViewSurfaceBackend>
    makeWebViewSurfaceBackend(WebWindowSurface& window);
} // namespace eacp::Graphics
