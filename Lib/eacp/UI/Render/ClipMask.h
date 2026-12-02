#pragma once

#include "../Common.h"

#include <eacp/GPUWidgets/View/ClipCoverage.h>

namespace eacp::UI
{
// The coverage everything drawn under a clip is multiplied by, beyond the
// scissor rect: up to two masks and up to two rounded rects, all applied at
// once.
//
// A shape here is already a colour times a mask -- that is what the coverage
// atlas is -- so clipping to a vector region is one more multiply rather than a
// stencil, a second pass or a render target. A mask clip's own coverage is
// rasterized into the same atlas by the same kernel, and the fragment reads it
// at the position it is being drawn at; a rounded rect is the fills' own
// distance field, read with no texture at all.
//
// It is renderer *state* and not a per-shape field, which is the trade to know
// about: a run of shapes under one clip costs nothing per shape and a change of
// clip costs a batch break, exactly as the scissor rect does. Set once per
// clipped group rather than once per shape.
//
// Every renderer the tier draws with reads it -- shapes, meshes, images, layers
// and glyphs -- so text under a shaped clip is cut by the shape. What it cannot
// do is hold more than two of a kind; see Graphics::reduceClipToShape for what
// a third does. GPUWidgets::ClipCoverage is the shader half.
using ClipMask = GPUWidgets::CoverageClip;

inline bool sameClipMask(const ClipMask& a, const ClipMask& b)
{
    return a == b;
}
} // namespace eacp::UI
