#pragma once

#include "Path.h"

namespace eacp::GPUWidgets
{
enum class LineCap
{
    Butt,
    Round,
    Square
};

enum class LineJoin
{
    Miter,
    Round,
    Bevel
};

struct StrokeStyle
{
    float width = 1.f;
    LineCap cap = LineCap::Butt;
    LineJoin join = LineJoin::Miter;

    // A multiple of the width.
    float miterLimit = 4.f;
};

// Lengths in path units: on, off, on, off.
struct DashPattern
{
    Vector<float> lengths;
    float offset = 0.f;

    // Also true when the lengths sum to zero or any is negative or NaN.
    bool isEmpty() const;
};

// Returns open sub-paths. Apply before strokeToFill.
Path dashPath(const Path& path, const DashPattern& dash);

// Fill the result with FillRule::NonZero; even-odd leaves holes.
Path strokeToFill(const Path& path, const StrokeStyle& style);
} // namespace eacp::GPUWidgets
