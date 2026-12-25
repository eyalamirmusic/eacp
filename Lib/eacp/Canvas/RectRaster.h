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

// The 8-bit coverage of a column or a row of pixels along its own axis; `widened`
// is what counts where the other axis is full.
struct LineCoverage
{
    int plain = 0;
    int widened = 0;
};

// The coverage of the pixel where a column and a row, in either order, cross.
int crossedCoverage(const LineCoverage& column, const LineCoverage& row);

// The mask of a function above as its columns and its rows from the top, the first
// of them at column `left` and row `top` of the mask.
struct RectCoverage
{
    Vector<LineCoverage> columns;
    Vector<LineCoverage> rows;
    int left = 0;
    int top = 0;
};

RectCoverage coverageOfBox(const SubpixelBox& box, int width, int height);
RectCoverage coverageOfFillRect(const Rect& rect, const PixelBox& box, int height);
RectCoverage coverageOfBox(const SubpixelBox& box,
                           const Rect& clip,
                           int width,
                           int height,
                           const std::optional<PixelBox>& shadowedClip = {});
RectCoverage coverageOfFillRect(const Rect& rect,
                                const Rect& clip,
                                int width,
                                int height,
                                const std::optional<PixelBox>& shadowedClip = {});
} // namespace eacp::Canvas
