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

// The same for the pixels of `box`, which may lie outside the bitmap, `height`
// high. Left of and below the origin the rect's sides quantize towards it.
Mask rasterizeFillRect(const Rect& rect, const PixelBox& box, int height);

// The rect with its sides where rasterizeFillRect quantizes them.
Rect quantizedFillRect(const Rect& rect);

// Whether every side lies between pixels, to 1/256 pixel.
bool hasWholeSides(const Rect& rect);

// A box or a fillRect rect inside a clip made of rects alone: per axis and
// pixel, the lower sides' 8-bit coverages multiplied, the upper sides' too, the
// two added less 255, then multiplied across. With `shadowedClip`, the pixels the
// clip touches, the shape has a shadow: if a side of the clip is not whole, an axis
// on which the shape starts in an earlier pixel than the clip gives the shape's last
// pixel the clip's own last coverage.
Mask rasterizeBox(const SubpixelBox& box,
                  const Rect& clip,
                  int width,
                  int height,
                  const std::optional<PixelBox>& shadowedClip = {});
Mask rasterizeFillRect(const Rect& rect,
                       const Rect& clip,
                       int width,
                       int height,
                       const std::optional<PixelBox>& shadowedClip = {});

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
