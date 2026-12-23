#pragma once

#include "Rasterizer.h"

#include <optional>

namespace eacp::Canvas
{
// The rect a box clip becomes: its polygon's bounds, and two such rects'
// intersection, empty when they miss.
Rect clipBoundsOf(const Polygon& polygon);
Rect intersectClipRects(const Rect& a, const Rect& b);

// The intersection of the clips set so far, and fills' coverage through it. While
// every clip is an axis-aligned box it stays a rect, which box and fillRect fills
// meet side by side; otherwise it is a mask.
class ClipRegion
{
public:
    void intersect(const Path& path, FillRule rule, int width, int height);

    Mask fill(const Path& path, FillRule rule, int width, int height) const;
    Mask fillRect(const Rect& rect, int width, int height) const;

    // Coverage drawn by the general route, such as a glyph's, through the clip.
    Mask apply(Mask coverage) const;

private:
    Mask applyMask(Mask coverage, bool coverageIsBox) const;

    std::optional<Mask> mask;
    std::optional<Rect> rect;
};
} // namespace eacp::Canvas
