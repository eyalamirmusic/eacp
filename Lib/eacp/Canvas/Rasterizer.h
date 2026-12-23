#pragma once

#include "Coverage.h"
#include "RectRaster.h"

namespace eacp::Canvas
{
// A path's coverage on a width x height bitmap: an axis-aligned four-corner
// path through rasterizeBox, anything else through accumulateCoverage.
Mask rasterize(const Path& path, FillRule rule, int width, int height);
Mask rasterize(const Vector<Polygon>& polygons,
               FillRule rule,
               int width,
               int height);
} // namespace eacp::Canvas
