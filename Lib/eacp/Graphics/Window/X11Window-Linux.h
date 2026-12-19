#pragma once

#include "LinuxWindowNative-Linux.h"

namespace eacp::Graphics
{
// Surfaceless when no window could be made.
std::unique_ptr<LinuxWindowNative> makeX11WindowNative(const WindowOptions& options,
                                                       WindowEvents& events);
} // namespace eacp::Graphics
