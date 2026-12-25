#include "Color.h"
#include "Mask.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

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

Rgba8 fade(Rgba8 colour, int amount)
{
    return perChannel(
        colour, colour, [&](int c, int) { return multiplyRounding(c, amount); });
}

// (s * sourceShare + d * destinationShare) / 255, rounded once.
Rgba8 mix(Rgba8 destination, Rgba8 source, int sourceShare, int destinationShare)
{
    return perChannel(
        destination,
        source,
        [&](int s, int d)
        { return (s * sourceShare + d * destinationShare + 127) / full; });
}

// sourceIn, with the destination's alpha as `sourceShare`, and sourceOut, with
// the rest of it.
Rgba8 sourceWithin(Rgba8 destination, Rgba8 source, int sourceShare, int coverage)
{
    auto covered = multiplyRounding(sourceShare, coverage);
    return perChannel(destination,
                      source,
                      [&](int s, int d)
                      {
                          return multiplyRounding(s, covered)
                                 + multiplyRounding(d, full - coverage);
                      });
}

Rgba8 sourceWithinAndOver(Rgba8 destination,
                          Rgba8 source,
                          int sourceShare,
                          int coverage)
{
    if (source.a == full)
        return sourceWithin(destination, source, sourceShare, coverage);

    auto faded = fade(source, coverage);
    return mix(destination, faded, sourceShare, full - faded.a);
}

Rgba8 plusDarker(Rgba8 destination, Rgba8 source)
{
    auto alpha = std::min(source.a + destination.a, full);
    auto result = perChannel(destination,
                             source,
                             [&](int s, int d)
                             {
                                 auto darkness =
                                     (source.a - s) + (destination.a - d);
                                 return std::max(alpha - darkness, 0);
                             });
    result.a = (std::uint8_t) alpha;
    return result;
}

Rgba8 plusLighter(Rgba8 destination, Rgba8 source)
{
    return perChannel(
        destination, source, [](int s, int d) { return std::min(s + d, full); });
}

// The mode that draws the same where the destination's alpha is 1 and only the
// coverage and source decide its fourth byte.
BlendMode onOpaqueDestination(BlendMode mode)
{
    switch (mode)
    {
        case BlendMode::sourceIn:
            return BlendMode::copy;
        case BlendMode::sourceOut:
            return BlendMode::clear;
        case BlendMode::sourceAtop:
            return BlendMode::normal;
        case BlendMode::destinationAtop:
            return BlendMode::destinationIn;
        case BlendMode::exclusiveOr:
            return BlendMode::destinationOut;
        default:
            return mode;
    }
}

bool isSeparable(BlendMode mode)
{
    return mode >= BlendMode::multiply && mode <= BlendMode::exclusion;
}

// One premultiplied channel of the source and of the destination, with their
// alphas.
struct ChannelPair
{
    int source = 0;
    int destination = 0;
    int sourceAlpha = 0;
    int destinationAlpha = 0;
};

int multiplied(const ChannelPair& pair)
{
    return 2 * pair.source * pair.destination;
}

int screened(const ChannelPair& pair)
{
    return pair.sourceAlpha * pair.destinationAlpha
           - 2 * (pair.destinationAlpha - pair.destination)
                 * (pair.sourceAlpha - pair.source);
}

int dodged(const ChannelPair& pair)
{
    if (pair.destination == 0)
        return 0;

    if (pair.source >= pair.sourceAlpha)
        return full * full;

    return pair.destination * pair.sourceAlpha * pair.sourceAlpha
           / (pair.sourceAlpha - pair.source);
}

int burned(const ChannelPair& pair)
{
    auto both = pair.sourceAlpha * pair.destinationAlpha;
    auto darkness = pair.destinationAlpha - pair.destination;

    if (darkness <= 0)
        return both;

    if (pair.source == 0)
        return -full * full;

    return both - darkness * pair.sourceAlpha * pair.sourceAlpha / pair.source;
}

int softened(const ChannelPair& pair)
{
    if (pair.destinationAlpha == 0)
        return 0;

    auto lightness = 2 * pair.source - pair.sourceAlpha;
    auto change = std::abs(lightness) * pair.destination
                  * (pair.destinationAlpha - pair.destination);
    auto roundedUp = (change + pair.destinationAlpha - 1) / pair.destinationAlpha;

    return pair.destination * pair.sourceAlpha
           + (lightness < 0 ? -roundedUp : roundedUp);
}

// A separable mode's colour where the source and the destination overlap, times
// 255. Dodging and burning can pass the overlap's own range.
int overlapped(const ChannelPair& pair, BlendMode mode)
{
    auto sourceShare = pair.source * pair.destinationAlpha;
    auto destinationShare = pair.destination * pair.sourceAlpha;
    auto product = pair.source * pair.destination;

    switch (mode)
    {
        case BlendMode::multiply:
            return product;
        case BlendMode::screen:
            return sourceShare + destinationShare - product;
        case BlendMode::overlay:
            return 2 * pair.destination <= pair.destinationAlpha ? multiplied(pair)
                                                                 : screened(pair);
        case BlendMode::darken:
            return std::min(sourceShare, destinationShare);
        case BlendMode::lighten:
            return std::max(sourceShare, destinationShare);
        case BlendMode::colorDodge:
            return dodged(pair);
        case BlendMode::colorBurn:
            return burned(pair);
        case BlendMode::softLight:
            return softened(pair);
        case BlendMode::hardLight:
            return 2 * pair.source <= pair.sourceAlpha + 1 ? multiplied(pair)
                                                           : screened(pair);
        case BlendMode::difference:
            return std::abs(sourceShare - destinationShare);
        case BlendMode::exclusion:
            return sourceShare + destinationShare - 2 * product;
        default:
            return 0;
    }
}

Rgba8 blendSeparable(Rgba8 destination,
                     Rgba8 source,
                     BlendMode mode,
                     BitmapAlpha bitmapAlpha)
{
    if (source.a == 0)
        return destination;

    if (bitmapAlpha == BitmapAlpha::ignored)
        destination.a = full;

    auto alpha =
        source.a + destination.a - multiplyRounding(source.a, destination.a);
    auto limit = mode == BlendMode::colorDodge ? alpha : full;

    auto blendChannel = [&](int s, int d)
    {
        auto apart = s * (full - destination.a) + d * (full - source.a);
        auto sum = apart + overlapped({s, d, source.a, destination.a}, mode);
        return std::min((std::max(sum, 0) + 127) / full, limit);
    };

    auto result = perChannel(destination, source, blendChannel);
    result.a = (std::uint8_t) alpha;
    return result;
}

int divideHalfToEven(int numerator, int denominator)
{
    auto quotient = numerator / denominator;
    auto twiceRest = 2 * (numerator % denominator);
    auto isTie = twiceRest == denominator;
    auto roundsUp = twiceRest > denominator || (isTie && quotient % 2 == 1);
    return quotient + (roundsUp ? 1 : 0);
}

int divideHalfDown(int numerator, int denominator)
{
    return (2 * numerator + denominator - 1) / (2 * denominator);
}

int dodgedInLayer(const ChannelPair& pair)
{
    if (pair.destination == 0 || pair.source >= pair.sourceAlpha)
        return dodged(pair);

    return divideHalfToEven(pair.destination * pair.sourceAlpha * pair.sourceAlpha,
                            pair.sourceAlpha - pair.source);
}

// Times 255, a result halfway between n and n + 1 goes to n for n of 0, 64 and
// 128 alone, as it does in CoreGraphics' 32-bit floats.
int burnedInLayer(const ChannelPair& pair, int apart)
{
    auto darkness = pair.destinationAlpha - pair.destination;

    if (darkness <= 0 || pair.source == 0)
        return apart + burned(pair);

    auto shade = darkness * pair.sourceAlpha * pair.sourceAlpha;
    auto sum = apart + pair.sourceAlpha * pair.destinationAlpha
               - divideHalfDown(shade, pair.source);
    auto shadeIsHalf = 2 * (shade % pair.source) == pair.source;
    auto roundsDown = sum == full / 2 + 1 || sum == 64 * full + full / 2 + 1
                      || sum == 128 * full + full / 2 + 1;
    return shadeIsHalf && roundsDown ? sum - 1 : sum;
}

int softenedInLayer(const ChannelPair& pair)
{
    if (pair.destinationAlpha == 0)
        return 0;

    auto lightness = 2 * pair.source - pair.sourceAlpha;
    auto change = pair.destination
                  - divideHalfToEven(pair.destination * pair.destination,
                                     pair.destinationAlpha);
    return pair.destination * pair.sourceAlpha + lightness * change;
}

int overlappedInLayer(const ChannelPair& pair, BlendMode mode)
{
    switch (mode)
    {
        case BlendMode::colorDodge:
            return dodgedInLayer(pair);
        case BlendMode::softLight:
            return softenedInLayer(pair);
        default:
            return overlapped(pair, mode);
    }
}

Rgba8 blendSeparableLayer(Rgba8 destination,
                          Rgba8 source,
                          BlendMode mode,
                          BitmapAlpha bitmapAlpha)
{
    if (bitmapAlpha == BitmapAlpha::ignored)
        destination.a = full;

    if (source.a == 0)
        return destination;

    auto alpha =
        source.a + destination.a - multiplyRounding(source.a, destination.a);
    auto limit = mode == BlendMode::colorDodge ? alpha : full;

    auto blendChannel = [&](int s, int d)
    {
        auto apart = s * (full - destination.a) + d * (full - source.a);

        if (mode == BlendMode::multiply)
            return (apart + 127) / full + multiplyRounding(s, d);

        auto pair = ChannelPair {s, d, source.a, destination.a};
        auto sum = mode == BlendMode::colorBurn
                       ? burnedInLayer(pair, apart)
                       : apart + overlappedInLayer(pair, mode);
        return std::min((std::max(sum, 0) + 127) / full, limit);
    };

    auto result = perChannel(destination, source, blendChannel);

    if (mode != BlendMode::multiply && mode != BlendMode::hardLight)
        result.a = (std::uint8_t) alpha;

    return result;
}

// s * sourceShare / 255 + d * destinationShare / 255, each term rounded.
Rgba8 mixRoundingEach(Rgba8 destination,
                      Rgba8 source,
                      int sourceShare,
                      int destinationShare)
{
    return perChannel(destination,
                      source,
                      [&](int s, int d)
                      {
                          return multiplyRounding(s, sourceShare)
                                 + multiplyRounding(d, destinationShare);
                      });
}

bool isHsl(BlendMode mode)
{
    return mode >= BlendMode::hue && mode <= BlendMode::luminosity;
}

// Red, green and blue on their way through an HSL mode, where they can leave
// the range of a byte.
struct Primaries
{
    int lowest() const { return std::min({r, g, b}); }
    int highest() const { return std::max({r, g, b}); }
    int saturation() const { return highest() - lowest(); }
    int luminosity() const { return (77 * r + 151 * g + 28 * b + 128) >> 8; }

    int r = 0;
    int g = 0;
    int b = 0;
};

template <typename Function>
Primaries perPrimary(const Primaries& colour, Function&& function)
{
    return {function(colour.r), function(colour.g), function(colour.b)};
}

Primaries operator-(const Primaries& a, const Primaries& b)
{
    return {a.r - b.r, a.g - b.g, a.b - b.b};
}

Rgba8 withinAlpha(Rgba8 colour)
{
    return perChannel(
        colour, colour, [&](int c, int) { return std::min(c, (int) colour.a); });
}

Primaries fadedPrimaries(Rgba8 colour, int amount)
{
    auto faded = fade(colour, amount);
    return {faded.r, faded.g, faded.b};
}

// value * numerator / denominator, the ratio cut to 16 bits of fraction and the
// product rounded; 0 when the denominator is.
int scaleByRatio(int value, int numerator, int denominator)
{
    if (denominator == 0)
        return 0;

    auto ratio = (numerator << 16) / denominator;
    return (value * ratio + (1 << 15)) >> 16;
}

Primaries
    scaleAround(int centre, const Primaries& colour, int numerator, int denominator)
{
    auto scaleOne = [&](int c)
    { return centre + scaleByRatio(c - centre, numerator, denominator); };
    return perPrimary(colour, scaleOne);
}

Primaries withSaturation(const Primaries& colour, int saturation)
{
    auto lowest = colour.lowest();
    auto range = colour.saturation();
    auto stretch = [&](int c)
    { return scaleByRatio(c - lowest, saturation, range); };
    return perPrimary(colour, stretch);
}

Primaries
    withLuminosityOf(const Primaries& reference, const Primaries& colour, int limit)
{
    auto shift = (reference - colour).luminosity();
    auto shifted = [&](int c) { return c + shift; };
    auto result = perPrimary(colour, shifted);
    auto luminosity = result.luminosity();
    auto lowest = result.lowest();
    auto highest = result.highest();

    if (lowest < 0)
        result = scaleAround(luminosity, result, luminosity, luminosity - lowest);

    if (highest > limit)
        result = scaleAround(
            luminosity, result, limit - luminosity, highest - luminosity);

    return result;
}

Primaries hslOverlap(const Primaries& source,
                     const Primaries& destination,
                     BlendMode mode,
                     int limit)
{
    switch (mode)
    {
        case BlendMode::hue:
            return withLuminosityOf(destination,
                                    withSaturation(source, destination.saturation()),
                                    limit);
        case BlendMode::saturation:
            return withLuminosityOf(destination,
                                    withSaturation(destination, source.saturation()),
                                    limit);
        case BlendMode::color:
            return withLuminosityOf(destination, source, limit);
        default:
            return withLuminosityOf(source, destination, limit);
    }
}

Rgba8 blendHsl(Rgba8 destination,
               Rgba8 source,
               BlendMode mode,
               BitmapAlpha bitmapAlpha)
{
    if (source.a == 0)
        return destination;

    if (bitmapAlpha == BitmapAlpha::ignored)
        destination.a = full;

    source = withinAlpha(source);
    destination = withinAlpha(destination);

    auto bothAlphas = multiplyRounding(source.a, destination.a);
    auto overlap = hslOverlap(fadedPrimaries(source, destination.a),
                              fadedPrimaries(destination, source.a),
                              mode,
                              bothAlphas);

    auto apart = mix(destination, source, full - destination.a, full - source.a);

    auto wrappedSum = [](int a, int b) { return (std::uint8_t) (a + b); };

    return {wrappedSum(apart.r, overlap.r),
            wrappedSum(apart.g, overlap.g),
            wrappedSum(apart.b, overlap.b),
            (std::uint8_t) (source.a + destination.a - bothAlphas)};
}

template <typename Blend>
Rgba8 blendOntoOpaque(Rgba8 destination, BlendMode mode, Blend&& blendAs)
{
    if (mode == BlendMode::destinationOver)
        return destination;

    if (mode == BlendMode::plusDarker)
        destination.a = full;

    return blendAs(destination, onOpaqueDestination(mode));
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

Rgba8 blend(Rgba8 destination,
            Rgba8 source,
            int coverage,
            BlendMode mode,
            BitmapAlpha bitmapAlpha)
{
    if (isSeparable(mode))
        return blendSeparable(
            destination, fade(source, coverage), mode, bitmapAlpha);

    if (isHsl(mode))
        return blendHsl(destination, fade(source, coverage), mode, bitmapAlpha);

    if (bitmapAlpha == BitmapAlpha::ignored)
    {
        auto blendAs = [&](Rgba8 onto, BlendMode reduced)
        { return blend(onto, source, coverage, reduced); };
        return blendOntoOpaque(destination, mode, blendAs);
    }

    auto uncovered = full - coverage;
    auto beyond = full - destination.a;
    auto fadedAlpha = multiplyRounding(source.a, coverage);

    switch (mode)
    {
        case BlendMode::copy:
            return copy(destination, source, coverage);
        case BlendMode::clear:
            return clear(destination, coverage);
        case BlendMode::sourceIn:
            return sourceWithin(destination, source, destination.a, coverage);
        case BlendMode::sourceOut:
            return sourceWithin(destination, source, beyond, coverage);
        case BlendMode::sourceAtop:
            return sourceWithinAndOver(destination, source, destination.a, coverage);
        case BlendMode::exclusiveOr:
            return sourceWithinAndOver(destination, source, beyond, coverage);
        case BlendMode::destinationOver:
            return mix(destination, fade(source, coverage), beyond, full);
        case BlendMode::destinationIn:
            return fade(destination, fadedAlpha + uncovered);
        case BlendMode::destinationOut:
            return fade(destination, full - fadedAlpha);
        case BlendMode::destinationAtop:
            return mix(
                destination, fade(source, coverage), beyond, fadedAlpha + uncovered);
        case BlendMode::plusDarker:
            return plusDarker(destination, fade(source, coverage));
        case BlendMode::plusLighter:
            return plusLighter(destination, fade(source, coverage));
        default:
            break;
    }

    return sourceOver(destination, source, coverage);
}

Rgba8 blendShading(Rgba8 destination,
                   Rgba8 source,
                   int alpha,
                   int coverage,
                   BlendMode mode,
                   BitmapAlpha bitmapAlpha)
{
    auto faded = fade(source, alpha);

    if (isSeparable(mode))
        return blendSeparable(destination, fade(faded, coverage), mode, bitmapAlpha);

    if (isHsl(mode))
        return blendHsl(destination, fade(faded, coverage), mode, bitmapAlpha);

    if (bitmapAlpha == BitmapAlpha::ignored)
    {
        auto blendAs = [&](Rgba8 onto, BlendMode reduced)
        { return blendShading(onto, source, alpha, coverage, reduced); };
        return blendOntoOpaque(destination, mode, blendAs);
    }

    auto uncovered = full - coverage;
    auto beyond = full - destination.a;

    switch (mode)
    {
        case BlendMode::copy:
            return mix(destination, faded, coverage, uncovered);
        case BlendMode::sourceIn:
            return mix(destination,
                       faded,
                       multiplyRounding(destination.a, coverage),
                       uncovered);
        case BlendMode::sourceOut:
            return mix(
                destination, faded, multiplyRounding(beyond, coverage), uncovered);
        case BlendMode::destinationOver:
            return mix(destination, faded, multiplyRounding(beyond, coverage), full);
        case BlendMode::clear:
        case BlendMode::destinationIn:
        case BlendMode::destinationAtop:
            return blend(destination, faded, coverage, mode);
        default:
            return blend(destination, fade(faded, coverage), full, mode);
    }
}

Rgba8 blendLayer(Rgba8 destination,
                 Rgba8 source,
                 int coverage,
                 ClipEdges edges,
                 BlendMode mode,
                 BitmapAlpha bitmapAlpha)
{
    if (coverage == 0)
        return destination;

    auto covered = fade(source, coverage);

    if (isSeparable(mode))
        return blendSeparableLayer(destination, covered, mode, bitmapAlpha);

    auto asShading = [&]
    { return blendShading(destination, source, full, coverage, mode, bitmapAlpha); };

    if (bitmapAlpha == BitmapAlpha::ignored)
    {
        auto result = asShading();

        if (edges == ClipEdges::hard
            && (mode == BlendMode::normal || mode == BlendMode::sourceAtop))
            result.a = full;

        return result;
    }

    auto uncovered = full - coverage;
    auto beyond = full - destination.a;

    switch (mode)
    {
        case BlendMode::sourceIn:
            return mix(destination, covered, destination.a, uncovered);
        case BlendMode::sourceOut:
            return mix(destination, covered, beyond, uncovered);
        case BlendMode::sourceAtop:
            return mixRoundingEach(
                destination, covered, destination.a, full - covered.a);
        case BlendMode::destinationOver:
            return mixRoundingEach(destination, covered, beyond, full);
        case BlendMode::destinationAtop:
            if (edges == ClipEdges::hard)
                return mixRoundingEach(destination, covered, beyond, covered.a);

            return blend(destination, source, coverage, mode);
        default:
            return asShading();
    }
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
