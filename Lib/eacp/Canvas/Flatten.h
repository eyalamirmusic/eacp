#pragma once

#include "Path.h"

namespace eacp::Canvas
{
// One closed contour; the edge from the last point back to the first is implied.
using Polygon = Vector<Point>;

// The largest second difference of a cubic's control points, in pixels, that is
// drawn as one line.
constexpr auto defaultFlatteningTolerance = 1.0 / 15.0;

// No polygons for a path with a NaN or infinite coordinate. A tolerance of 0,
// below or NaN halves each curve to the depth limit, 65,536 lines.

Vector<Polygon> flatten(const Path& path,
                        double tolerance = defaultFlatteningTolerance);
} // namespace eacp::Canvas
