#pragma once

#include "Edges.h"
#include "Mask.h"

namespace eacp::Canvas
{
// The exact area of each pixel inside the filled region, as min(floor(256 *
// area), 255).
Mask accumulateCoverage(const EdgePieces& pieces, FillRule rule);
} // namespace eacp::Canvas
