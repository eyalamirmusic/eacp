#pragma once

#include "Flatten.h"

#include <eacp/Core/Utils/Pimpl.h>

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
    // Counted from the bottom.
    int row() const;

    std::int64_t x0 = 0;
    std::int64_t y0 = 0;
    std::int64_t x1 = 0;
    std::int64_t y1 = 0;
};

using RowPieces = Span<const EdgePiece>;

struct EdgePieces
{
    // The pieces of pixel row r counted from the bottom, in the order the
    // edges made them.
    RowPieces row(int r) const;

    int width = 0;
    int height = 0;

    // Row after row; row r is [rowStarts[r], rowStarts[r + 1]).
    Vector<EdgePiece> pieces;
    Vector<int> rowStarts;
};

// Where a bitmap's lower left pixel is on a canvas. Coordinates left of or below the
// canvas's own origin snap towards it.
struct EdgeOrigin
{
    int left = 0;
    int bottom = 0;
};

// Clips each edge to the bitmap (parts left or right of it are moved onto its
// side), snaps it, and steps it through the rows. A polygon with a NaN or
// infinite coordinate makes no pieces.
EdgePieces buildEdgePieces(const Vector<Polygon>& polygons,
                           int width,
                           int height,
                           const EdgeOrigin& origin = {});

// Edge i of a polygon runs from its point i to the next.
struct EdgePosition
{
    int polygon = 0;
    int edge = 0;
};

// The edges [first, end), polygon after polygon.
struct EdgeRange
{
    EdgePosition first {};
    EdgePosition end {};
};

// buildEdgePieces some edges at a time, reusing its memory. One thread at a time.
class EdgeStepper
{
public:
    EdgeStepper();

    void clear();

    // Adds the edges' pieces for a width x height bitmap to getPieces(). The
    // polygons' coordinates are finite.
    void step(const Vector<Polygon>& polygons,
              const EdgeRange& edges,
              int width,
              int height,
              const EdgeOrigin& origin = {});

    // In the order the edges made them.
    const Vector<EdgePiece>& getPieces() const;

    // buildEdgePieces into result, clearing the stepper first.
    void build(const Vector<Polygon>& polygons,
               int width,
               int height,
               EdgePieces& result);

private:
    friend EdgePieces buildEdgePieces(const Vector<Polygon>& polygons,
                                      int width,
                                      int height,
                                      const EdgeOrigin& origin);

    struct Impl;
    Pimpl<Impl> impl;
};
} // namespace eacp::Canvas
