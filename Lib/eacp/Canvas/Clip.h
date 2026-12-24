#pragma once

#include "ClipBounds.h"
#include "Color.h"
#include "Rasterizer.h"

#include <optional>

namespace eacp::Canvas
{
// The rect a box clip becomes: its polygon's bounds, and two such rects'
// intersection, empty when they miss.
Rect clipBoundsOf(const Polygon& polygon);
Rect intersectClipRects(const Rect& a, const Rect& b);

// Where a bitmap lies on the canvas whose coordinates its paths are in: all of it,
// or the box of a layer. The edges of general paths are cut at the bitmap's sides
// and rounded from its corner.
struct BitmapPlace
{
    BitmapPlace(int width, int height);
    BitmapPlace(const PixelBox& boxToUse, int width, int height);

    bool isEmpty() const { return width() == 0 || height() == 0; }
    bool isWholeCanvas() const;
    int width() const { return box.right - box.left; }
    int height() const { return box.bottom - box.top; }

    // Canvas coordinates to the bitmap's own, and a box's.
    Transform toBitmap() const;
    PixelBox toBitmap(const PixelBox& boxOnCanvas) const;

    // The bitmap's coverage on the canvas, 0 around it.
    Mask onCanvas(Mask coverage) const;

    PixelBox box;
    int canvasWidth = 0;
    int canvasHeight = 0;
};

// The intersection of the clips set so far, and fills' coverage through it. While
// every clip is an axis-aligned box it stays a rect, which box and fillRect fills
// meet side by side; otherwise it is a mask.
class ClipRegion
{
public:
    void intersect(const Path& path, FillRule rule, const BitmapPlace& place);

    Mask fill(const Path& path, FillRule rule, const BitmapPlace& place) const;
    Mask fillRect(const Rect& rect, int width, int height) const;

    // Coverage drawn by the general route, such as a glyph's, through the clip.
    Mask apply(Mask coverage) const;

    // The box of the bitmap's pixels the clips touch, some perhaps with no
    // coverage: the whole bitmap with no clip, nothing when they miss each other.
    std::optional<PixelBox> getPixelBox(const BitmapPlace& place) const;

    // How a layer over `box` meets the clip. A clip that includes a path is soft
    // everywhere when it is anywhere.
    ClipEdges getEdgesWithin(const PixelBox& box) const;

private:
    Mask applyMask(Mask coverage, bool coverageIsBox) const;

    std::optional<Mask> mask;
    std::optional<Rect> rect;
    ClipExtent extent;
    bool maskIsSoft = false;
};
} // namespace eacp::Canvas
