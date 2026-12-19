#pragma once

#include "ViewSurfaceBackend-Linux.h"

namespace eacp::Graphics
{
struct X11WindowSurface;

std::unique_ptr<ViewSurfaceBackend>
    makeX11ViewSurfaceBackend(X11WindowSurface& window);

// Called when RandR reports an output mode change.
void x11FramePacerRateChanged();
} // namespace eacp::Graphics
