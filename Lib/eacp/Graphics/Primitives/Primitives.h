#pragma once

#include "../Common.h"
#include <eacp/Core/Geometry/Geometry.h>

#include <cstdint>
#include <initializer_list>

namespace eacp::Graphics
{
using Point = Geometry::Point<float>;
using Insets = Geometry::Insets<float>;
using Rect = Geometry::Rectangle<float>;

// Corners bigger than the rect they round are out of contract for the platform
// path builders, so every rounded-rect call site fits the radius first.
float clampedCornerRadius(const Rect& rect, float radius);

// The constructors, gray and withAlpha are constexpr so a theme written with
// them can be a compile-time table that lives in rodata. The named, packed and
// 8-bit factories are defined out of line.
struct Color
{
    constexpr Color() = default;

    constexpr Color(float rToUse, float gToUse, float bToUse, float aToUse = 1.f)
        : r(rToUse)
        , g(gToUse)
        , b(bToUse)
        , a(aToUse)
    {
    }

    static constexpr Color gray(float value, float alpha = 1.f)
    {
        return {value, value, value, alpha};
    }

    static Color white(float alpha = 1.f);
    static Color black(float alpha = 1.f);

    // Fully transparent black: what a fill that should draw nothing holds, and
    // the far end of a fade to nothing.
    static Color transparent();

    // The pure primaries and secondaries, each channel at 0 or 1. Note that
    // green is the full-intensity (0, 1, 0) -- the colour CSS and JUCE call
    // "lime" -- and not their darker 0x008000 "green".
    static Color red(float alpha = 1.f);
    static Color green(float alpha = 1.f);
    static Color blue(float alpha = 1.f);
    static Color yellow(float alpha = 1.f);
    static Color cyan(float alpha = 1.f);
    static Color magenta(float alpha = 1.f);

    // 8-bit channels, 0-255 each -- what a design tool or a colour picker hands
    // over.
    static Color fromRGBA8(std::uint8_t red8,
                           std::uint8_t green8,
                           std::uint8_t blue8,
                           std::uint8_t alpha8 = 255);

    // A packed 0xAARRGGBB, the layout juce::Colour takes. The alpha byte is
    // part of the value, so 0xff0000 is a *transparent* red -- write
    // 0xffff0000, or use fromRGB for a colour without one.
    static Color fromARGB(std::uint32_t argb);

    // A packed opaque 0xRRGGBB, the way a colour is written in CSS. Any bits
    // above the low 24 are ignored.
    static Color fromRGB(std::uint32_t rgb, float alpha = 1.f);

    // A point on the HSV wheel: the hue in degrees, wrapped into [0, 360) so
    // any angle works, and saturation and value in [0, 1].
    static Color
        fromHSV(float hueDegrees, float saturation, float value, float alpha = 1.f);

    // The relative luminance by the Rec. 709 weights, alpha ignored.
    constexpr float luminance() const
    {
        return 0.2126f * r + 0.7152f * g + 0.0722f * b;
    }

    // The inverse of fromARGB: each channel clamped to [0, 1] and rounded to
    // the nearest byte.
    std::uint32_t toARGB() const;

    constexpr Color withAlpha(float alpha) const { return {r, g, b, alpha}; }

    // The straight blend from this colour (0) to `other` (1), alpha included,
    // as juce::Colour::interpolatedWith. `proportion` is clamped to [0, 1], so
    // an overshooting animation curve cannot push a channel out of range.
    Color interpolatedWith(const Color& other, float proportion) const;

    Color brighter(float amount = 0.1f) const;
    Color darker(float amount = 0.1f) const;

    float r = 0.f;
    float g = 0.f;
    float b = 0.f;
    float a = 1.f;
};

struct GradientStop
{
    Color color;
    float position = 0.f;
};

struct LinearGradient
{
    LinearGradient() = default;
    LinearGradient(Point startToUse,
                   Point endToUse,
                   std::initializer_list<GradientStop> stopsToUse);

    Point start;
    Point end;
    Vector<GradientStop> stops;
};

} // namespace eacp::Graphics
