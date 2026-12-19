#pragma once

#include "LinuxWindowNative-Linux.h"

// The Wayland toplevel: a wl_surface under a libdecor frame.

namespace eacp::Graphics
{
// Surfaceless when no compositor answered.
std::unique_ptr<LinuxWindowNative>
    makeWaylandWindowNative(const WindowOptions& options, WindowEvents& events);
} // namespace eacp::Graphics
