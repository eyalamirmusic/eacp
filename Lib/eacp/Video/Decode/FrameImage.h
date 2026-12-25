#pragma once

#include "VideoFrame.h"

#include <eacp/Graphics/Image/Image.h>

namespace eacp::Video
{
// Copies into a straight-RGBA Image; empty for an invalid frame.
Graphics::Image toImage(const VideoFrame& frame);

// Straight-alpha BGRA rows `bytesPerRow` apart; empty for null pixels or a bad size.
Graphics::Image
    imageFromBgra(const std::uint8_t* bgra, int width, int height, int bytesPerRow);

// Empty on backends whose frames always carry CPU pixels.
Graphics::Image nativeBufferToImage(void* buffer);
} // namespace eacp::Video
