#pragma once

#include "../Common.h"

namespace eacp::GPUWidgets
{
// A rect of a coverage atlas (uv) and where it lands in the drawn space
// (region). Fragments outside region are clipped.
struct ClipMaskRegion
{
    bool isEmpty() const;

    Graphics::Rect region;
    Graphics::Rect uv;
};

// Radii must already fit the rect (see UI::fittedRadii).
struct ClipRoundedRect
{
    bool isEmpty() const;

    Graphics::Rect rect;

    float topLeft = 0.f;
    float topRight = 0.f;
    float bottomRight = 0.f;
    float bottomLeft = 0.f;
};

// The intersection of up to two masks and two rounded rects, applied on top of
// the scissor rect. The shader side is ClipUniforms (ClipCoverage.h).
struct CoverageClip
{
    static constexpr int maxMasks = 2;
    static constexpr int maxRoundedRects = 2;

    bool isEmpty() const;
    int getMaskCount() const;
    int getRoundedRectCount() const;

    // False when every slot is taken; adding one already held returns true.
    bool add(const ClipMaskRegion& mask);
    bool add(const ClipRoundedRect& rounded);

    // Moves the regions, not the atlas rects they read.
    CoverageClip translated(Graphics::Point offset) const;

    bool operator==(const CoverageClip&) const;

    ClipMaskRegion masks[maxMasks];
    ClipRoundedRect roundedRects[maxRoundedRects];
};

void packClipMask(const ClipMaskRegion& mask,
                  const Graphics::Rect& opaqueUV,
                  Array<float, 4>& region,
                  Array<float, 4>& uv);
} // namespace eacp::GPUWidgets
