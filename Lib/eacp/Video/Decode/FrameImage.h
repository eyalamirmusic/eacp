#pragma once

#include "VideoFrame.h"

#include <eacp/Graphics/Image/Image.h>

namespace eacp::Video
{
// Copies into a straight-RGBA Image; empty for an invalid frame.
Graphics::Image toImage(const VideoFrame& frame);

// Empty on backends whose frames always carry CPU pixels.
Graphics::Image nativeBufferToImage(void* buffer);
} // namespace eacp::Video
