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

// Call before building a rounded rect: the path builders expect the radius to fit.
float clampedCornerRadius(const Rect& rect, float radius);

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

    // Transparent black.
    static Color transparent();

    // Each channel at 0 or 1: green is (0, 1, 0), CSS "lime".
    static Color red(float alpha = 1.f);
    static Color green(float alpha = 1.f);
    static Color blue(float alpha = 1.f);
    static Color yellow(float alpha = 1.f);
    static Color cyan(float alpha = 1.f);
    static Color magenta(float alpha = 1.f);

    static Color fromRGBA8(std::uint8_t red8,
                           std::uint8_t green8,
                           std::uint8_t blue8,
                           std::uint8_t alpha8 = 255);

    // 0xAARRGGBB: 0xff0000 is a transparent red; use fromRGB for opaque colours.
    static Color fromARGB(std::uint32_t argb);

    // 0xRRGGBB; bits above the low 24 are ignored.
    static Color fromRGB(std::uint32_t rgb, float alpha = 1.f);

    // Hue in degrees, wrapped into [0, 360); saturation and value in [0, 1].
    static Color
        fromHSV(float hueDegrees, float saturation, float value, float alpha = 1.f);

    // Rec. 709 relative luminance; alpha ignored.
    constexpr float luminance() const
    {
        return 0.2126f * r + 0.7152f * g + 0.0722f * b;
    }

    // Each channel clamped to [0, 1] and rounded to the nearest byte.
    std::uint32_t toARGB() const;

    constexpr Color withAlpha(float alpha) const { return {r, g, b, alpha}; }

    // Alpha included; `proportion` is clamped to [0, 1].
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
