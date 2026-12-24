#include "Color.h"
#include "Mask.h"

#include <algorithm>
#include <cmath>

namespace eacp::Canvas
{
namespace
{
constexpr auto full = 255;

float unitFloat(double value)
{
    return (float) unitInterval(value);
}

std::uint8_t premultiplyChannel(float channel, float alpha255)
{
    auto product = channel * alpha255;
    auto rounded = product + 0.5f;
    return (std::uint8_t) (int) rounded;
}

int multiplyRounding(int a, int b)
{
    return (a * b + 127) / full;
}

// s * m / 255 + d * (255 - m) / 255, each term in 16-bit fractions.
int interpolate(int source, int destination, int coverage)
{
    auto sourceTerm = (source * coverage * 257) >> 8;
    auto destinationTerm = (destination * (full - coverage) * 257) >> 8;
    return (sourceTerm + destinationTerm + 2) >> 8;
}

template <typename Function>
Rgba8 perChannel(Rgba8 destination, Rgba8 source, Function&& function)
{
    return {(std::uint8_t) function(source.r, destination.r),
            (std::uint8_t) function(source.g, destination.g),
            (std::uint8_t) function(source.b, destination.b),
            (std::uint8_t) function(source.a, destination.a)};
}

Rgba8 copy(Rgba8 destination, Rgba8 source, int coverage)
{
    return perChannel(destination,
                      source,
                      [&](int s, int d) { return interpolate(s, d, coverage); });
}

Rgba8 sourceOver(Rgba8 destination, Rgba8 source, int coverage)
{
    if (source.a == full)
        return copy(destination, source, coverage);

    auto sourceAlpha = multiplyRounding(source.a, coverage);
    return perChannel(destination,
                      source,
                      [&](int s, int d)
                      {
                          return multiplyRounding(s, coverage)
                                 + multiplyRounding(d, full - sourceAlpha);
                      });
}

Rgba8 clear(Rgba8 destination, int coverage)
{
    return perChannel(destination,
                      destination,
                      [&](int, int d)
                      { return multiplyRounding(d, full - coverage); });
}
} // namespace

double unitInterval(double value)
{
    if (std::isnan(value))
        return 0.0;

    return std::clamp(value, 0.0, 1.0);
}

Rgba8 premultiply(double red, double green, double blue, double alpha)
{
    auto alpha255 = unitFloat(alpha) * 255.0f;
    return {premultiplyChannel(unitFloat(red), alpha255),
            premultiplyChannel(unitFloat(green), alpha255),
            premultiplyChannel(unitFloat(blue), alpha255),
            premultiplyChannel(1.0f, alpha255)};
}

Rgba8 blend(Rgba8 destination, Rgba8 source, int coverage, BlendMode mode)
{
    switch (mode)
    {
        case BlendMode::copy:
            return copy(destination, source, coverage);
        case BlendMode::clear:
            return clear(destination, coverage);
        case BlendMode::normal:
            break;
    }

    return sourceOver(destination, source, coverage);
}

Rgba8 blendShading(
    Rgba8 destination, Rgba8 source, int alpha, int coverage, BlendMode mode)
{
    auto faded = perChannel(
        source, source, [&](int s, int) { return multiplyRounding(s, alpha); });

    switch (mode)
    {
        case BlendMode::copy:
            return perChannel(
                destination,
                faded,
                [&](int s, int d)
                { return (s * coverage + d * (full - coverage) + 127) / full; });
        case BlendMode::clear:
            return clear(destination, coverage);
        case BlendMode::normal:
            break;
    }

    auto covered = perChannel(
        faded, faded, [&](int s, int) { return multiplyRounding(s, coverage); });
    return sourceOver(destination, covered, full);
}

ColorBitmap::ColorBitmap(int widthToUse, int heightToUse)
    : width(widthToUse)
    , height(heightToUse)
{
    pixels.resize(bitmapPixelCount(width, height));
}

Rgba8 ColorBitmap::at(int x, int rowFromTop) const
{
    return pixels[rowFromTop * width + x];
}

Rgba8& ColorBitmap::at(int x, int rowFromTop)
{
    return pixels[rowFromTop * width + x];
}
} // namespace eacp::Canvas
