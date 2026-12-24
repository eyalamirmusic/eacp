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

// A mask that still needs the edge pieces of `polygons` accumulated into it by
// `rule`; one with no polygons is finished.
struct UnfinishedMask
{
    Mask mask {};
    Vector<Polygon> polygons {};
    FillRule rule = FillRule::nonZero;
};

// rasterize up to its buildEdgePieces.
UnfinishedMask
    beginRasterize(const Path& path, FillRule rule, int width, int height);
} // namespace eacp::Canvas
