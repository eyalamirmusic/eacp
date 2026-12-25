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
// the box of a layer, or the box of a shape with a shadow, the last two perhaps past
// the canvas. The edges of general paths are cut at the bitmap's sides and rounded
// from its corner.
struct BitmapPlace
{
    BitmapPlace(int width, int height);
    BitmapPlace(const PixelBox& boxToUse, int width, int height);
    BitmapPlace(const PixelBox& boxToUse,
                const PixelBox& frameToUse,
                int width,
                int height);

    bool isEmpty() const { return width() == 0 || height() == 0; }
    bool isWholeCanvas() const;
    int width() const { return box.right - box.left; }
    int height() const { return box.bottom - box.top; }

    // Canvas coordinates to the bitmap's own, and a box's.
    Transform toBitmap() const;
    PixelBox toBitmap(const PixelBox& boxOnCanvas) const;

    // A rectangle of the canvas, y down from the top of the bitmap, and the transform
    // that maps canvas coordinates so.
    Rect fromTop(const Rect& rectOnCanvas) const;
    Transform fromTop() const;

    // The bitmap's coverage of the frame, 0 around it.
    Mask inFrame(Mask coverage) const;

    // The frame as the bitmap.
    BitmapPlace framePlace() const;

    PixelBox box;

    // The pixels a mask through the clip covers: the canvas, or more in a layer
    // that reaches past it.
    PixelBox frame;
    int canvasWidth = 0;
    int canvasHeight = 0;
};

// A shape's coverage of a bitmap before any clip, and whether it took a rectangle
// route.
struct ShapeCoverage
{
    Mask mask;
    bool isBox = false;
};

ShapeCoverage coverageOf(const Path& path, FillRule rule, const BitmapPlace& place);
ShapeCoverage coverageOfFillRect(const Rect& rect, const BitmapPlace& place);

// The intersection of the clips set so far, and fills' coverage through it. While
// every clip is an axis-aligned box it stays a rect, which box and fillRect fills
// meet side by side; otherwise it is a mask.
class ClipRegion
{
public:
    void intersect(const Path& path, FillRule rule, const BitmapPlace& place);

    // For a shape with a shadow, `shadowedClip` is the clip's pixel box.
    Mask fill(const Path& path,
              FillRule rule,
              const BitmapPlace& place,
              const std::optional<PixelBox>& shadowedClip = {}) const;
    Mask fillRect(const Rect& rect,
                  const BitmapPlace& place,
                  const std::optional<PixelBox>& shadowedClip = {}) const;

    // Whether it is a rect with a side between pixels.
    bool isPartialRect() const;

    // Coverage of the place's frame through the clip: a box's, or that of the
    // general route, such as a glyph's.
    Mask apply(Mask coverage,
               const BitmapPlace& place,
               bool coverageIsBox = false) const;

    // The box of the bitmap's pixels the clips touch, some perhaps with no
    // coverage: the whole bitmap with no clip, nothing when they miss each other.
    std::optional<PixelBox> getPixelBox(const BitmapPlace& place) const;

    // How a layer over `box` meets the clip. A clip that includes a path is soft
    // everywhere when it is anywhere.
    ClipEdges getEdgesWithin(const PixelBox& box) const;

private:
    // Its coverage of another frame: 0 outside its own when a path is in it.
    Mask maskIn(const BitmapPlace& framePlace) const;

    std::optional<Mask> mask;
    PixelBox frame;
    std::optional<Rect> rect;
    ClipExtent extent;
    bool maskIsSoft = false;
};
} // namespace eacp::Canvas
