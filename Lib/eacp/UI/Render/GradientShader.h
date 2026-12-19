#pragma once

#include "Gradient.h"

#include <eacp/GPU/Codegen/ShaderMembers.h>

namespace eacp::UI
{
// Takes `map` and `ramp` as packGradient fills them, and `kind` as it returns.
// Returns `flat` for kind 0.
GPU::Float4 gradientFill(const GPU::Float4& flat,
                         const GPU::Float2& position,
                         const GPU::Float4& map,
                         const GPU::Float4& ramp,
                         const GPU::Float& kind,
                         GPU::Uniform<GPU::Texture2D>& ramps);

// Fills the two four-float instance fields gradientFill reads; returns its
// `kind`: 0 none, 1 linear, 2 radial.
float packGradient(const GradientFill& fill, float* map, float* ramp);
} // namespace eacp::UI
