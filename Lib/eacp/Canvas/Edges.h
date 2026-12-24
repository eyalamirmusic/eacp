#pragma once

#include "Flatten.h"

#include <cstdint>

namespace eacp::Canvas
{
constexpr auto subpixelBits = 12;
constexpr auto subpixelScale = std::int64_t {1} << subpixelBits;

// v * 4096 rounded half up: a coordinate in subpixel units, v clamped to
// +-2^30 pixels and NaN taken as 0.
std::int64_t snapToSubpixel(double v);

// A straight piece of an edge in subpixel units, y up, lying within one pixel
// row, oriented as its edge runs. Pieces with no height are never made.
struct EdgePiece
{
    std::int64_t x0 = 0;
    std::int64_t y0 = 0;
    std::int64_t x1 = 0;
    std::int64_t y1 = 0;
};

// rows[r] holds the pieces of pixel row r counted from the bottom.
struct EdgePieces
{
    int width = 0;
    int height = 0;
    Vector<Vector<EdgePiece>> rows;
};

// Clips each edge to the bitmap (parts left or right of it are moved onto its
// side), snaps it, and steps it through the rows.
EdgePieces buildEdgePieces(const Vector<Polygon>& polygons, int width, int height);
} // namespace eacp::Canvas
