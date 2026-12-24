#pragma once

#include "Mask.h"
#include "Path.h"

#include <array>
#include <cstdint>

namespace eacp::Canvas
{
// An open polyline in device space; a closed subpath repeats its start.
using Polyline = Vector<Point>;

// Positions in the per-pixel work carry 24 fractional bits; masks are at most
// 32767 pixels along each axis.
constexpr auto hairlinePositionBits = 24;
constexpr std::int32_t hairlineOne = 1 << hairlinePositionBits;

// Values of the rows of a column a segment ends in, from the row firstRow.
struct HairlineEndColumn
{
    std::int32_t firstRow = 0;
    std::array<std::uint16_t, 6> values {};
};

// A segment stepped along its major axis, a pixel column (a row, for y) at a
// time over the columns [first, last) inside the mask. In column first + k the
// line's centre on the minor axis is origin + (centre + k * stepWhole +
// floor(k * stepFraction / 2^24)) / 2^24. A row of a whole column holds the
// stroke's width table at the band's profile there (hairlineProfile); the
// columns startColumn and endColumn hold their HairlineEndColumn values.
struct HairlineSegment
{
    std::int32_t yMajor = 0;
    std::int32_t level = 0;
    std::int32_t first = 0;
    std::int32_t last = 0;
    std::int32_t startColumn = 0;
    std::int32_t endColumn = 0;
    std::int32_t origin = 0;
    std::int32_t centre = 0;
    std::int32_t stepWhole = 0;
    std::int32_t stepFraction = 0;
    std::int32_t slope = 0;
    std::int32_t halfThickness = 0;
    HairlineEndColumn start;
    HairlineEndColumn end;
};

// A rectangle's pixels: the columns [left, right] and rows [top, bottom]
// inside the mask, and the value of a pixel by whether its column is the
// rectangle's first (firstColumn), an inner or its last (lastColumn), and
// likewise its row.
struct HairlineRectangle
{
    std::int32_t firstColumn = 0;
    std::int32_t lastColumn = 0;
    std::int32_t firstRow = 0;
    std::int32_t lastRow = 0;
    std::int32_t left = 0;
    std::int32_t right = 0;
    std::int32_t top = 0;
    std::int32_t bottom = 0;
    std::array<std::array<std::uint16_t, 3>, 3> values {};
};

// Everything per pixel of a thin stroke's straight segments, as integers, and
// the width table: floor(value * width) for each value 0 to 256.
struct HairlineStroke
{
    Vector<HairlineSegment> segments;
    Vector<HairlineRectangle> rectangles;
    std::array<std::uint16_t, 257> widthTable {};
};

// The set-up, the only floating point: lines at most one pixel wide as
// CGContextStrokePath draws them. A stroke of one horizontal or vertical
// segment covers ceil(256 a) - 1 of each pixel's area a of its rectangle of
// the given width, lengthened by capExtension at both ends. Otherwise each
// segment steps along its major axis (y when |dy| = |dx|) with a band of
// thickness sqrt(1 + slope^2) centred on the line at each column's centre; a
// column the segment ends in takes floor(P * share * width) of the share of it
// the segment covers, the others floor(P * width).
HairlineStroke hairlineStroke(const Vector<Polyline>& lines,
                              double width,
                              double capExtension,
                              int maskWidth,
                              int maskHeight);

// The row of the line's centre in column first + k and the centre within it,
// in fixed point.
struct HairlineCentre
{
    std::int32_t row = 0;
    std::int32_t fraction = 0;
};

HairlineCentre hairlineCentre(const HairlineSegment& segment, std::int32_t k);

// floor(256 * area) of a segment's band in the row `row` relative to the
// centre's row, the band's area exact to 24 bits; a level segment puts
// floor(256 a) + 1 in the row holding its upper edge and the rest of 256 in
// the row below.
std::int32_t hairlineProfile(const HairlineSegment& segment,
                             std::int32_t fraction,
                             std::int32_t row);

// The rows, relative to the centre's row, a column's band can reach.
std::int32_t hairlineLowestRow(const HairlineSegment& segment,
                               std::int32_t fraction);
std::int32_t hairlineHighestRow(const HairlineSegment& segment,
                                std::int32_t fraction);

// The coverage, with 32-bit integer operations only. Where whole columns of
// several segments meet, the largest counts in full and the others a quarter,
// rounded down; end columns and rectangles add; the total is clamped to 255.
Mask hairlineCoverage(const HairlineStroke& stroke, int maskWidth, int maskHeight);
} // namespace eacp::Canvas
