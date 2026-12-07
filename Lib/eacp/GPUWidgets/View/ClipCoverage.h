#pragma once

#include "CoverageClip.h"

#include <eacp/GPU/Codegen/ShaderMembers.h>

namespace eacp::GPUWidgets
{
// The shader half of a CoverageClip, one set of uniforms a program holds beside
// its own and a function its fragment stage multiplies by.
//
// Written once for every renderer that can be clipped -- the UI tier's shapes,
// meshes, images and layers, and Text's glyphs -- which is why it lives below
// both rather than in either: a quad, a triangle and a glyph differ in how a
// fragment is reached and not at all in what the clip then does to it.
//
// An empty slot is the same arithmetic as a used one rather than a branch: a
// mask slot pointed at the atlas's opaque texel multiplies by one, a rounded
// slot a million points across cuts nothing. So an unclipped fragment pays two
// fetches of a texel in cache for the whole frame and two distance fields, the
// trade against a pipeline per combination and a batch break between them. A
// renderer that wants its unclipped path free -- GlyphRenderer -- builds a
// second program without these instead.
struct ClipUniforms
{
    // The uniforms, named for the shader; call from reflectMembers, before the
    // textures.
    void reflect(GPU::ShaderVisitor& visitor);

    // How much of the clip reaches a fragment at `position`, in the space the
    // clip was given in. `atlas` is the coverage atlas the masks are rects of.
    GPU::Float coverage(const GPU::Float2& position,
                        GPU::Uniform<GPU::Texture2D>& atlas);

    // Fills the uniforms from a clip and the uv of the atlas texel that stands
    // for no mask at all.
    void set(const CoverageClip& clip, const Graphics::Rect& opaqueUV);

    // A mask as (x, y, 1/width, 1/height) and its atlas rect as
    // (u, v, width, height).
    GPU::Uniform<GPU::Float4> maskRegion0;
    GPU::Uniform<GPU::Float4> maskUV0;
    GPU::Uniform<GPU::Float4> maskRegion1;
    GPU::Uniform<GPU::Float4> maskUV1;

    // A rounded rect as (centre x, centre y, half width, half height) and its
    // radii clockwise from the top-left.
    GPU::Uniform<GPU::Float4> roundedRect0;
    GPU::Uniform<GPU::Float4> roundedRadii0;
    GPU::Uniform<GPU::Float4> roundedRect1;
    GPU::Uniform<GPU::Float4> roundedRadii1;
};

// The rounded-box distance at `local`, measured from the box's centre: negative
// inside, positive outside. The radius is whichever of the four (clockwise from
// the top-left) belongs to the quarter `local` is in.
GPU::Float roundedBoxDistance(const GPU::Float2& local,
                              const GPU::Float2& halfSize,
                              const GPU::Float4& radii);
} // namespace eacp::GPUWidgets
