#pragma once

#include "Common.h"

#include <eacp/GPUWidgets/Path/Path.h>

namespace eacp::SVG
{
struct SVGElement;
struct Viewport;

bool isShapeTag(const std::string& tag);

// In the element's own units, untransformed; empty for a non-shape.
GPUWidgets::Path buildGeometry(const SVGElement& element,
                               const Viewport& viewport,
                               float flatness);
} // namespace eacp::SVG
