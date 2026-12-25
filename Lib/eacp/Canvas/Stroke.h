#pragma once

#include "Hairline.h"
#include "Mask.h"
#include "Path.h"
#include "Rasterizer.h"

#include <optional>

namespace eacp::Canvas
{
enum class LineCap
{
    butt,
    round,
    square
};

enum class LineJoin
{
    miter,
    round,
    bevel
};

// CoreGraphics' line width, cap, join, miter limit and dash, in user space.
struct StrokeStyle
{
    double width = 1.0;
    LineCap cap = LineCap::butt;
    LineJoin join = LineJoin::miter;
    double miterLimit = 10.0;

    // Alternating on and off lengths; empty, or none of them positive, for a
    // solid line. A negative or NaN length, or a phase that is not finite, is
    // a solid line too; an infinite length is one dash or gap to the end.
    Vector<double> dashes;
    double dashPhase = 0.0;
};

// Past this many dashes and gaps along the whole path, the path is left solid.
constexpr auto largestDashCount = 1 << 16;

// Each subpath cut into its dashes, one open subpath a dash, as
// CGPathCreateCopyByDashingPath cuts it. Nothing for a path with a NaN or
// infinite coordinate.
Path dashPath(const Path& path, const Vector<double>& dashes, double phase);

// The outline whose non-zero fill is the stroke, as
// CGPathCreateCopyByStrokingPath builds it, after dashing when the style has
// dashes. In the path's own space. Nothing for a path with a NaN or infinite
// coordinate.
Path strokeOutline(const Path& path, const StrokeStyle& style);

// A stroke as CGContextStrokePath draws it: the device-space outline to fill
// with the non-zero rule, or for a thin line its straight runs for
// hairlineStroke and a one-pixel butt-ended contour for each curve segment,
// each filled on its own, their coverage added, clamped and scaled by the
// stroke's width table.
struct DeviceStroke
{
    Path outline;
    bool thin = false;
    Vector<Polyline> hairlines;
    Path curveRibbons;
    double hairlineWidth = 1.0;
    double capExtension = 0.0;
};

// Nothing for a width of 0, below, infinite or NaN, or for a path or transform
// with a NaN or infinite part. A line at most one pixel wide under a similarity
// transform is thin, dashed first, without joins, and without caps except on
// a single horizontal or vertical segment. A wider line whose dash lengths add
// up to less than a pixel along it is solid.
std::optional<DeviceStroke> deviceStroke(const Path& path,
                                         const StrokeStyle& style,
                                         const Transform& transform);

Mask strokeCoverage(const DeviceStroke& stroke, int width, int height);

// strokeCoverage up to its buildEdgePieces; a thin stroke's mask is finished.
UnfinishedMask
    beginStrokeCoverage(const DeviceStroke& stroke, int width, int height);
} // namespace eacp::Canvas
