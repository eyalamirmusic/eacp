#pragma once

#include "Edges.h"
#include "Mask.h"

#include <optional>

namespace eacp::Canvas
{
// An axis-aligned box in subpixel units, y up.
struct SubpixelBox
{
    std::int64_t left = 0;
    std::int64_t bottom = 0;
    std::int64_t right = 0;
    std::int64_t top = 0;
};

// The bounds of a single four-corner contour whose sides, once snapped, run
// alternately horizontal and vertical. A side counts as vertical when it
// leans less than one pixel in 4096 rows; a horizontal one must be exact.
std::optional<SubpixelBox> findAxisAlignedBox(const Vector<Polygon>& polygons);

// A box filled the way a rectangular path is: 8-bit coverage a side, then
// multiplied across.
Mask rasterizeBox(const SubpixelBox& box, int width, int height);

// CGContextFillRect: the rect in 1/256 pixel, one unit off each side's
// coverage, then multiplied across. An infinite side reaches past the bitmap;
// a rect with a NaN, or whose side is NaN, covers nothing.
Mask rasterizeFillRect(const Rect& rect, int width, int height);

// A box or a fillRect rect inside a clip made of rects alone: per axis and
// pixel, the lower sides' 8-bit coverages multiplied, the upper sides' too, the
// two added less 255, then multiplied across.
Mask rasterizeBox(const SubpixelBox& box, const Rect& clip, int width, int height);
Mask rasterizeFillRect(const Rect& rect, const Rect& clip, int width, int height);

// The part of a width x height coverage mask that holds every pixel other
// than zero: `mask`, its top-left pixel at column `left` and row `top` from
// the top; an empty mask when every pixel is zero.
struct MaskWindow
{
    Mask mask;
    int left = 0;
    int top = 0;
};

// The functions above, each giving the same pixels within its window only.
MaskWindow rasterizeBoxWindow(const SubpixelBox& box, int width, int height);
MaskWindow rasterizeFillRectWindow(const Rect& rect, int width, int height);
MaskWindow rasterizeBoxWindow(const SubpixelBox& box,
                              const Rect& clip,
                              int width,
                              int height);
MaskWindow rasterizeFillRectWindow(const Rect& rect,
                                   const Rect& clip,
                                   int width,
                                   int height);
} // namespace eacp::Canvas
