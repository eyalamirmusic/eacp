#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>

namespace eacp::Canvas
{
// A premultiplied 8-bit pixel, in a bitmap's byte order.
struct Rgba8
{
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 0;

    bool operator==(const Rgba8&) const = default;
};

// CGBlendMode's modes.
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

// Whether a bitmap's fourth byte is its alpha (kCGImageAlphaPremultipliedLast)
// or every pixel counts as opaque (kCGImageAlphaNoneSkipLast).
enum class BitmapAlpha
{
    premultiplied,
    ignored
};

// The value clamped to 0 to 1, NaN taken as 0, as CoreGraphics takes a
// colour's parts and the global alpha.
double unitInterval(double value);

// An sRGB colour with straight alpha, each part clamped to 0 to 1, as
// CoreGraphics premultiplies it into 8 bits. The only floating-point step.
Rgba8 premultiply(double red, double green, double blue, double alpha);

// One pixel after `source` lands on it at `coverage`, 0 to 255, in 32-bit
// integers.
Rgba8 blend(Rgba8 destination,
            Rgba8 source,
            int coverage,
            BlendMode mode,
            BitmapAlpha bitmapAlpha = BitmapAlpha::premultiplied);

// One pixel after a shading's dithered `source` lands on it through the global
// alpha and the clip's coverage, each 0 to 255, in 32-bit integers.
Rgba8 blendShading(Rgba8 destination,
                   Rgba8 source,
                   int alpha,
                   int coverage,
                   BlendMode mode,
                   BitmapAlpha bitmapAlpha = BitmapAlpha::premultiplied);

// Whether a clip has whole pixels only where a layer lands, or partial ones too.
enum class ClipEdges
{
    hard,
    soft
};

// One pixel after a transparency layer's `source` lands on it through the clip's
// coverage at a global alpha of 1, in 32-bit integers; at a lower alpha it lands
// by blendShading.
Rgba8 blendLayer(Rgba8 destination,
                 Rgba8 source,
                 int coverage,
                 ClipEdges edges,
                 BlendMode mode,
                 BitmapAlpha bitmapAlpha = BitmapAlpha::premultiplied);

// 8-bit premultiplied RGBA, rows stored from the top of the bitmap.
struct ColorBitmap
{
    ColorBitmap() = default;
    ColorBitmap(int widthToUse, int heightToUse);

    Rgba8 at(int x, int rowFromTop) const;
    Rgba8& at(int x, int rowFromTop);

    int width = 0;
    int height = 0;
    Vector<Rgba8> pixels;
};
} // namespace eacp::Canvas
