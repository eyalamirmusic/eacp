#pragma once

#include "ViewSurfaceBackend-Linux.h"

namespace eacp::Graphics
{
struct WaylandWindowSurface;

std::unique_ptr<ViewSurfaceBackend>
    makeWaylandViewSurfaceBackend(WaylandWindowSurface& window);
} // namespace eacp::Graphics
