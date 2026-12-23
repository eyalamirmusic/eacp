#pragma once

#include "Mask.h"
#include "Path.h"

namespace eacp::Canvas
{
// An open polyline in device space; a closed subpath repeats its start.
using Polyline = Vector<Point>;

// Lines at most one pixel wide as CGContextStrokePath draws them. A stroke of
// one horizontal or vertical segment covers the exact area a of its rectangle
// of the given width, lengthened by capExtension at both ends, as
// ceil(256 * a) - 1. Otherwise each segment steps along its major axis (y when
// |dy| = |dx|), a pixel column (row) at a time: the column holds
// floor(256 * area) of a band of thickness hypot(1, slope) across it, centred
// on the line at the column's centre (for a level segment, floor(256 * a) + 1
// in the row holding its upper edge and the rest of 256 below); a column the
// segment ends in takes the share of it the segment covers. Each value is
// scaled by the width and floored. Where whole columns of several segments
// meet, the largest counts in full and the others a quarter; end columns add.
Mask hairlineCoverage(const Vector<Polyline>& lines,
                      double width,
                      double capExtension,
                      int maskWidth,
                      int maskHeight);
} // namespace eacp::Canvas
