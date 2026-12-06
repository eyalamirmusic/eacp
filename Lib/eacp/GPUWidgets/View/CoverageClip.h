#pragma once

#include "../Common.h"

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
//
// Plain data, kept apart from its shader half (ClipUniforms, ClipCoverage.h) so
// that what holds or passes a clip does not pull in the shader codegen.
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

// The packing ClipUniforms::set uses for one mask, apart so a test can check
// it without a program.
void packClipMask(const ClipMaskRegion& mask,
                  const Graphics::Rect& opaqueUV,
                  Array<float, 4>& region,
                  Array<float, 4>& uv);
} // namespace eacp::GPUWidgets
