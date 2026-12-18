#pragma once

#include "Path.h"

namespace eacp::GPUWidgets
{
// A triangle list. Each sub-path is ear-clipped as a simple polygon; holes and
// self-intersections are not handled.
Vector<Graphics::Point> tessellateFill(const Path& path);

// A triangle list with round joins and caps; empty when width <= 0. Triangles
// overlap at joins, so draw it opaque.
Vector<Graphics::Point> tessellateStroke(const Path& path, float width);

struct MeshVertex
{
    Graphics::Point position;
    float coverage = 1.f;
};

// A triangle list whose coverage ramps to zero across featherWidth (path units)
// centred on the outline. Empty when the path is not one small simple contour;
// fall back to a coverage mask then.
Vector<MeshVertex> tessellateAntialiasedFill(const Path& path, float featherWidth);
} // namespace eacp::GPUWidgets
