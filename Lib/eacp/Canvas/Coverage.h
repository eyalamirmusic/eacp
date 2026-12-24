#pragma once

#include "Edges.h"
#include "Mask.h"

#include <eacp/Core/Utils/Pimpl.h>

namespace eacp::Canvas
{
// The exact area of each pixel inside the filled region, as min(floor(256 *
// area), 255).
Mask accumulateCoverage(const EdgePieces& pieces, FillRule rule);

// The pixel rows [first, end), counted from the bottom.
struct RowRange
{
    int first = 0;
    int end = 0;
};

// accumulateCoverage some rows at a time, reusing its memory. One thread at a
// time; several may each fill other rows of one mask.
class CoverageAccumulator
{
public:
    CoverageAccumulator();

    // The mask is the pieces' size, and its pixels in the rows are 0.
    void accumulate(const EdgePieces& pieces,
                    FillRule rule,
                    const RowRange& rows,
                    Mask& mask);

private:
    struct Impl;
    Pimpl<Impl> impl;
};
} // namespace eacp::Canvas
