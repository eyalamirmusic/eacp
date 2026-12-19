#pragma once

#include <eacp/Core/Utils/WinInclude.h>

namespace eacp::Graphics
{
class Image;

// Null on an empty image or failure. The caller frees it with DestroyIcon.
HICON toHIcon(const Image& image);

// The hotspot is in pixels. The caller frees it with DestroyIcon.
HCURSOR toHCursor(const Image& image, int hotspotX, int hotspotY);
} // namespace eacp::Graphics
