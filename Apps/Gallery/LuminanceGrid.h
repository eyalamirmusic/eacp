#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <functional>
#include <string>

namespace eacp::Gallery
{
// A `--check` picture of a rendered frame: `width` x `height` cells, each the
// level `levelAt(x, y)` returns, 0 dark to 1 bright, drawn as one character of
// the ramp " .:-=+*#%@" (clamped to its ends), a row per string.
Vector<std::string> luminanceGrid(int width,
                                  int height,
                                  const std::function<float(int, int)>& levelAt);

// The same grid, each row on a line of its own through Console::print.
void printLuminanceGrid(int width,
                        int height,
                        const std::function<float(int, int)>& levelAt);
} // namespace eacp::Gallery
