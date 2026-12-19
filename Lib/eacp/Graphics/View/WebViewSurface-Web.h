#pragma once

#include "ViewSurfaceBackend-Linux.h"
#include "../Window/LinuxWindowSurface-Linux.h"

#include <string>

namespace eacp::Graphics
{
struct WebWindowSurface : LinuxWindowSurface
{
    int windowId = 0;

    // Empty while there is no canvas; nativeSurface.surface points into it.
    std::string canvasSelector;

    int pixelWidth = 0;
    int pixelHeight = 0;
};

std::unique_ptr<ViewSurfaceBackend>
    makeWebViewSurfaceBackend(WebWindowSurface& window);
} // namespace eacp::Graphics
