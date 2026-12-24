#pragma once

#include "Mask.h"
#include "Path.h"

namespace eacp::Canvas
{
// CGContextSetShadowWithColor's shadow: offset and blur in pixels, y up, and an
// sRGB colour with straight alpha.
struct Shadow
{
    Point offset;
    double blur = 0.0;
    double red = 0.0;
    double green = 0.0;
    double blue = 0.0;
    double alpha = 1.0;
};

// The columns to the right and rows up a shadow moves by: whole pixels, halves
// away from zero.
struct ShadowShift
{
    int right = 0;
    int up = 0;
};

ShadowShift shadowShiftOf(const Shadow& shadow);

// Pixels a blur reaches each way.
int shadowRadius(double blur);

// The blur's weights in 1/16384, the centre's first, then each distance's up to
// the last that is not 0; none when even the centre's is.
Vector<int> shadowWeights(int radius);

// The box a shape is rasterized within for its shadow and itself, when `clip`
// holds the pixels its clip touches.
PixelBox shadowedShapeBox(const PixelBox& clip, const Shadow& shadow);

// The least box whose pixels cast every shadow landing in `clip`.
PixelBox shadowCasterBox(const PixelBox& clip,
                         const Shadow& shadow,
                         const Vector<int>& weights);

// The shadow's coverage of the pixels in `frame`, within `landing` alone, for a
// shape whose coverage of those in `casterBox` is `caster`.
Mask castShadow(const Mask& caster,
                const PixelBox& casterBox,
                const ShadowShift& shift,
                const Vector<int>& weights,
                const PixelBox& landing,
                const PixelBox& frame);
} // namespace eacp::Canvas
