#pragma once

#include "Mask.h"
#include "Path.h"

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
    // solid line.
    Vector<double> dashes;
    double dashPhase = 0.0;
};

// Each subpath cut into its dashes, one open subpath a dash, as
// CGPathCreateCopyByDashingPath cuts it.
Path dashPath(const Path& path, const Vector<double>& dashes, double phase);

// The outline whose non-zero fill is the stroke, as
// CGPathCreateCopyByStrokingPath builds it, after dashing when the style has
// dashes. In the path's own space.
Path strokeOutline(const Path& path, const StrokeStyle& style);

// A stroke as CGContextStrokePath draws it: the device-space outline to fill
// with the non-zero rule, or with contoursApart each contour filled on its own
// and their coverage added; the coverage then multiplied by coverageScale.
struct DeviceStroke
{
    Path outline;
    double coverageScale = 1.0;
    bool contoursApart = false;
};

// Nothing for a width of 0. A line at most one pixel wide under a similarity
// transform is drawn a segment at a time, one pixel wide and without joins,
// its coverage scaled by its width.
std::optional<DeviceStroke> deviceStroke(const Path& path,
                                         const StrokeStyle& style,
                                         const Transform& transform);

Mask strokeCoverage(const DeviceStroke& stroke, int width, int height);
} // namespace eacp::Canvas
