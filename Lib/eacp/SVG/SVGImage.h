#pragma once

#include "SVGElement.h"

#include <eacp/Graphics/Image/Image.h>

#include <string_view>

namespace eacp::SVG
{
// Main thread. Straight-alpha RGBA; invalid without a GPU device or valid markup.
Graphics::Image renderToImage(const SVGElement& root, int width, int height);
Graphics::Image renderToImage(std::string_view markup, int width, int height);
} // namespace eacp::SVG
