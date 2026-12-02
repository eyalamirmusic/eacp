#pragma once

#include "Gradient.h"

#include <eacp/GPU/Codegen/ShaderMembers.h>

namespace eacp::UI
{
// The gradient the two shape renderers both evaluate, written once.
//
// ShapeBatch draws quads and MeshBatch draws triangles, and everything about how
// they get a fragment to shade differs -- but what a fragment does with a
// gradient once it has its position is the same arithmetic, and it is the sort
// of arithmetic that is wrong in ways nobody sees until a document reflects one
// across a shape. So it lives here rather than in both of them.
//
// `map` is the first four of the affine that takes a fragment into the
// gradient's own space and `origin` its last two; `kind` is 0 for no gradient, 1
// for linear and 2 for radial; `ramp` carries the spread mode and the row of the
// ramp texture. Returns the colour to fill with, which for kind 0 is `flat`
// unchanged.
GPU::Float4 gradientFill(const GPU::Float4& flat,
                         const GPU::Float2& position,
                         const GPU::Float4& map,
                         const GPU::Float4& ramp,
                         const GPU::Float& kind,
                         GPU::Uniform<GPU::Texture2D>& ramps);

// The two instance fields a gradient occupies, filled in from a resolved fill.
// `map` and `ramp` are the four-float slots the shader above reads, and the
// return is what its `kind` argument wants -- so a caller writes all three and
// has nothing left to get out of step.
//
// A negative row means the ramps had no space for this gradient. The shape is
// then drawn in its flat colour, which is a picture missing its shading rather
// than one drawn through a row belonging to somebody else.
float packGradient(const GradientFill& fill, float* map, float* ramp);
} // namespace eacp::UI
