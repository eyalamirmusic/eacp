#pragma once

namespace eacp::UI
{
// CoreGraphics' blend modes. See the UI README, "Painting on a canvas".
enum class BlendMode
{
    normal,
    multiply,
    screen,
    overlay,
    darken,
    lighten,
    colorDodge,
    colorBurn,
    softLight,
    hardLight,
    difference,
    exclusion,
    hue,
    saturation,
    color,
    luminosity,
    copy,
    clear,
    sourceIn,
    sourceOut,
    sourceAtop,
    destinationOver,
    destinationIn,
    destinationOut,
    destinationAtop,
    exclusiveOr,
    plusDarker,
    plusLighter
};
} // namespace eacp::UI
