#pragma once

#include "CoverageClip.h"

#include <eacp/GPU/Codegen/ShaderMembers.h>

namespace eacp::GPUWidgets
{
// The shader side of a CoverageClip: uniforms a program holds beside its own,
// and a factor its fragment stage multiplies by.
struct ClipUniforms
{
    // Call from reflectMembers, before the textures.
    void reflect(GPU::ShaderVisitor& visitor);

    // position is in the space the clip was given in; atlas is the coverage
    // atlas the masks are rects of.
    GPU::Float coverage(const GPU::Float2& position,
                        GPU::Uniform<GPU::Texture2D>& atlas);

    // opaqueUV is the atlas texel that stands for no mask.
    void set(const CoverageClip& clip, const Graphics::Rect& opaqueUV);

    // (x, y, 1/width, 1/height) and (u, v, width, height).
    GPU::Uniform<GPU::Float4> maskRegion0;
    GPU::Uniform<GPU::Float4> maskUV0;
    GPU::Uniform<GPU::Float4> maskRegion1;
    GPU::Uniform<GPU::Float4> maskUV1;

    // (centre x, centre y, half width, half height) and radii clockwise from the
    // top-left.
    GPU::Uniform<GPU::Float4> roundedRect0;
    GPU::Uniform<GPU::Float4> roundedRadii0;
    GPU::Uniform<GPU::Float4> roundedRect1;
    GPU::Uniform<GPU::Float4> roundedRadii1;
};

// Negative inside; local is measured from the box's centre, radii clockwise
// from the top-left.
GPU::Float roundedBoxDistance(const GPU::Float2& local,
                              const GPU::Float2& halfSize,
                              const GPU::Float4& radii);
} // namespace eacp::GPUWidgets
