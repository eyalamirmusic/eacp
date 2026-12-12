#include "Primitives.h"
#include <algorithm>
#include <cmath>

namespace eacp::Graphics
{
float clampedCornerRadius(const Rect& rect, float radius)
{
    auto largestFittingRadius = std::max(std::min(rect.w, rect.h) / 2.f, 0.f);
    return std::clamp(radius, 0.f, largestFittingRadius);
}

namespace
{
std::uint32_t colorChannelToByte(float channel)
{
    return static_cast<std::uint32_t>(std::clamp(channel, 0.f, 1.f) * 255.f + 0.5f);
}
} // namespace

Color Color::white(float alpha)
{
    return {1.f, 1.f, 1.f, alpha};
}

Color Color::black(float alpha)
{
    return {0.f, 0.f, 0.f, alpha};
}

Color Color::transparent()
{
    return {0.f, 0.f, 0.f, 0.f};
}

Color Color::red(float alpha)
{
    return {1.f, 0.f, 0.f, alpha};
}

Color Color::green(float alpha)
{
    return {0.f, 1.f, 0.f, alpha};
}

Color Color::blue(float alpha)
{
    return {0.f, 0.f, 1.f, alpha};
}

Color Color::yellow(float alpha)
{
    return {1.f, 1.f, 0.f, alpha};
}

Color Color::cyan(float alpha)
{
    return {0.f, 1.f, 1.f, alpha};
}

Color Color::magenta(float alpha)
{
    return {1.f, 0.f, 1.f, alpha};
}

Color Color::fromRGBA8(std::uint8_t red8,
                       std::uint8_t green8,
                       std::uint8_t blue8,
                       std::uint8_t alpha8)
{
    return {static_cast<float>(red8) / 255.f,
            static_cast<float>(green8) / 255.f,
            static_cast<float>(blue8) / 255.f,
            static_cast<float>(alpha8) / 255.f};
}

Color Color::fromARGB(std::uint32_t argb)
{
    return fromRGBA8(static_cast<std::uint8_t>((argb >> 16) & 0xff),
                     static_cast<std::uint8_t>((argb >> 8) & 0xff),
                     static_cast<std::uint8_t>(argb & 0xff),
                     static_cast<std::uint8_t>((argb >> 24) & 0xff));
}

Color Color::fromRGB(std::uint32_t rgb, float alpha)
{
    return fromARGB(rgb | 0xff000000u).withAlpha(alpha);
}

Color Color::fromHSV(float hueDegrees, float saturation, float value, float alpha)
{
    auto hue = std::fmod(hueDegrees, 360.f);

    if (hue < 0.f)
        hue += 360.f;

    auto sector = hue / 60.f;
    auto chroma = value * saturation;
    auto second = chroma * (1.f - std::abs(std::fmod(sector, 2.f) - 1.f));
    auto m = value - chroma;

    if (sector < 1.f)
        return {chroma + m, second + m, m, alpha};

    if (sector < 2.f)
        return {second + m, chroma + m, m, alpha};

    if (sector < 3.f)
        return {m, chroma + m, second + m, alpha};

    if (sector < 4.f)
        return {m, second + m, chroma + m, alpha};

    if (sector < 5.f)
        return {second + m, m, chroma + m, alpha};

    return {chroma + m, m, second + m, alpha};
}

std::uint32_t Color::toARGB() const
{
    return (colorChannelToByte(a) << 24) | (colorChannelToByte(r) << 16)
           | (colorChannelToByte(g) << 8) | colorChannelToByte(b);
}

Color Color::interpolatedWith(const Color& other, float proportion) const
{
    auto t = std::clamp(proportion, 0.f, 1.f);

    return {r + (other.r - r) * t,
            g + (other.g - g) * t,
            b + (other.b - b) * t,
            a + (other.a - a) * t};
}

Color Color::brighter(float amount) const
{
    return {std::min(r + amount, 1.f),
            std::min(g + amount, 1.f),
            std::min(b + amount, 1.f),
            a};
}

Color Color::darker(float amount) const
{
    return {std::max(r - amount, 0.f),
            std::max(g - amount, 0.f),
            std::max(b - amount, 0.f),
            a};
}

LinearGradient::LinearGradient(Point startToUse,
                               Point endToUse,
                               std::initializer_list<GradientStop> stopsToUse)
    : start(startToUse)
    , end(endToUse)
    , stops(stopsToUse)
{
}

} // namespace eacp::Graphics