#pragma once

#include <eacp/Core/Utils/WinInclude.h>

#include "../Primitives/Primitives.h"

namespace eacp::Graphics::detail
{
// `scale` is pixels per point; the result is the smallest pixel rect containing
// the points.
RECT toPhysicalPixels(const Rect& bounds, float scale);

// Shrinks and slides `frame` until it lies inside `work`, trimming each side
// independently; a shape rule must be reapplied afterwards.
void containWithinWorkArea(RECT& frame, const RECT& work);

// `point` in screen coordinates, `band` in physical pixels; returns an HT* code.
LRESULT resizeBandHitTest(const RECT& frame, POINT point, LONG band);
} // namespace eacp::Graphics::detail
