#pragma once

#include "../Common.h"

#include <eacp/GPU/Codegen/ShaderMembers.h>

namespace eacp::GPUWidgets
{
// One coverage mask a clip multiplies by: a rect of a coverage atlas, and where
// in the space being drawn it lands. A fragment's place inside `region` indexes
// the coverage; one outside it is outside the clip.
struct ClipMaskRegion
{
    bool isEmpty() const;

    Graphics::Rect region;
    Graphics::Rect uv;
};

// A rect with rounded corners a clip multiplies by, cut by the same
// rounded-box distance field the UI tier fills with. The radii run clockwise
// from the top-left, and have to fit the rect already (see UI::fittedRadii).
struct ClipRoundedRect
{
    bool isEmpty() const;

    Graphics::Rect rect;

    float topLeft = 0.f;
    float topRight = 0.f;
    float bottomRight = 0.f;
    float bottomLeft = 0.f;
};

// Everything a fragment is multiplied by beyond the scissor rect: up to two
// coverage masks and up to two rounded rects, all of them at once, so a clip
// inside a clip is their product -- the intersection -- rather than the last one
// set.
//
// Slots rather than masks composed into one, because composing needs a pass of
// its own and an atlas rect to hold the result every time either changes, where
// a slot is a uniform and a multiply. The cost is a bound: past two of a kind
// add() refuses, and the caller decides what that means (UI::Graphics narrows
// the rect clip to the refused region's bounds, so content never escapes the
// clips already in force, it only goes uncut by the innermost shape).
//
// Renderer *state* rather than a per-primitive field: a run under one clip pays
// nothing per primitive, and a change of clip is a batch break, as the scissor
// rect's is.
struct CoverageClip
{
    static constexpr int maxMasks = 2;
    static constexpr int maxRoundedRects = 2;

    bool isEmpty() const;
    int getMaskCount() const;
    int getRoundedRectCount() const;

    // Each takes the first free slot and returns false when there is none. One
    // already held is not taken twice, and counts as added.
    bool add(const ClipMaskRegion& mask);
    bool add(const ClipRoundedRect& rounded);

    // The same clip in a space moved by `offset`: its regions move, the atlas
    // rects they read do not.
    CoverageClip translated(Graphics::Point offset) const;

    bool operator==(const CoverageClip&) const;

    ClipMaskRegion masks[maxMasks];
    ClipRoundedRect roundedRects[maxRoundedRects];
};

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

// The packing ClipUniforms::set uses for one mask, apart so a test can check
// it without a program.
void packClipMask(const ClipMaskRegion& mask,
                  const Graphics::Rect& opaqueUV,
                  Array<float, 4>& region,
                  Array<float, 4>& uv);
} // namespace eacp::GPUWidgets
