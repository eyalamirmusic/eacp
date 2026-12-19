#pragma once

#include "ViewSurfaceBackend-Linux.h"
#include "../Window/LinuxWindowSurface-Linux.h"

struct ANativeWindow;

// The whole ANativeWindow goes to one presenting view at a time.

namespace eacp::Graphics
{
struct AndroidWindowSurface : LinuxWindowSurface
{
    ANativeWindow* nativeWindow = nullptr;

    int pixelWidth = 0;
    int pixelHeight = 0;
};

std::unique_ptr<ViewSurfaceBackend>
    makeAndroidViewSurfaceBackend(AndroidWindowSurface& window);
} // namespace eacp::Graphics
