#include "BlendKernels.h"

#include <eacp/GPU/CpuCompute/CpuCompute.h>

#include <algorithm>
#include <array>
#include <span>

namespace eacp::CanvasGPU
{
using namespace GPU;
using Canvas::BlendMode;

namespace
{
constexpr auto channelCount = 4;
constexpr auto alphaChannel = 3;

UInt multiplyRounding(const UInt& a, const UInt& b)
{
    return (a * b + 127u) / 255u;
}

// Neither operand may be negative: FXC warns about a signed divide.
Int divideNonNegative(const Int& numerator, const Int& denominator)
{
    return toInt(toUInt(numerator) / toUInt(denominator));
}

Int divideBy255(const Int& nonNegative)
{
    return toInt(toUInt(nonNegative) / 255u);
}

// Truncates toward zero, as a signed divide does; the denominator is positive.
Int divideSigned(const Int& numerator, const Int& denominator)
{
    auto magnitude = divideNonNegative(abs(numerator), denominator);
    return select(numerator < 0, -magnitude, magnitude);
}

Int multiplyRounding(const Int& a, const Int& b)
{
    return divideBy255(a * b + 127);
}

Bool isMode(const UInt& mode, BlendMode named)
{
    return mode == blendNumber(named);
}

Bool isModeWithin(const UInt& mode, BlendMode first, BlendMode last)
{
    return mode >= blendNumber(first) && mode <= blendNumber(last);
}

Bool isBasic(const UInt& mode)
{
    return isMode(mode, BlendMode::normal) || isMode(mode, BlendMode::copy)
           || isMode(mode, BlendMode::clear);
}

using Primaries = std::array<Int, 3>;

Int lowestOf(const Primaries& colour)
{
    return min(min(colour[0], colour[1]), colour[2]);
}

Int highestOf(const Primaries& colour)
{
    return max(max(colour[0], colour[1]), colour[2]);
}

Int luminosityOf(const Primaries& colour)
{
    return (colour[0] * 77 + colour[1] * 151 + colour[2] * 28 + 128) >> 8;
}

template <typename Function>
Primaries perPrimary(Function&& function)
{
    return {function(0), function(1), function(2)};
}
} // namespace

UInt premultiplied(const UInt& straight)
{
    auto alpha = straight >> 24u;
    auto channelAt = [&](unsigned shift)
    { return multiplyRounding((straight >> shift) & 255u, alpha) << shift; };
    return channelAt(0u) | channelAt(8u) | channelAt(16u) | (alpha << 24u);
}

bool landsByLayerRule(BlendMode mode, bool isFaded, Canvas::ClipEdges edges)
{
    if (isFaded)
        return false;

    if (mode >= BlendMode::multiply && mode <= BlendMode::exclusion)
        return true;

    if (mode == BlendMode::destinationAtop)
        return edges == Canvas::ClipEdges::hard;

    return mode == BlendMode::sourceIn || mode == BlendMode::sourceOut
           || mode == BlendMode::sourceAtop || mode == BlendMode::destinationOver;
}

// Each a byte: the source's channels faded by the coverage.
struct BlendKernelBase::Channels
{
    std::array<Int, channelCount> destination;
    std::array<Int, channelCount> source;
    std::array<Int, channelCount> faded;

    const Int& destinationAlpha() const { return destination[alphaChannel]; }
    const Int& sourceAlpha() const { return source[alphaChannel]; }
    const Int& fadedAlpha() const { return faded[alphaChannel]; }
};

WideArithmetic BlendKernelBase::defineWideArithmetic()
{
    auto arithmetic = WideArithmetic {};

    arithmetic.add64 = function<UInt2(UInt2, UInt2)>(
        "wideAdd64",
        [](UInt2 a, UInt2 b)
        {
            auto low = a.x() + b.x();
            return uint2(low, a.y() + b.y() + select(low < a.x(), 1u, 0u));
        });

    arithmetic.multiply32 = function<UInt2(UInt, UInt)>(
        "wideMultiply32",
        [](UInt a, UInt b)
        {
            auto a0 = a & 0xffffu;
            auto a1 = a >> 16u;
            auto b0 = b & 0xffffu;
            auto b1 = b >> 16u;
            auto low = a0 * b0;
            auto cross0 = a1 * b0;
            auto cross1 = a0 * b1;
            auto middle = (low >> 16u) + (cross0 & 0xffffu) + (cross1 & 0xffffu);
            return uint2((low & 0xffffu) | (middle << 16u),
                         a1 * b1 + (cross0 >> 16u) + (cross1 >> 16u)
                             + (middle >> 16u));
        });

    auto multiply32 = arithmetic.multiply32;

    arithmetic.multiplyBy = function<UInt2(UInt2, UInt)>(
        "wideMultiplyBy",
        [&](UInt2 a, UInt b)
        {
            auto low = var(multiply32(a.x(), b));
            return uint2(low.get().x(), low.get().y() + a.y() * b);
        });

    return arithmetic;
}

Int BlendKernelBase::integer(int value)
{
    return toInt(unsignedInteger((unsigned) value));
}

// Every product stays below 2^24.
UInt BlendKernelBase::basicBlend(const Pixels& pixels)
{
    auto m = var(pixels.coverage);
    auto destination = var(pixels.destination);
    auto source = var(pixels.source);
    auto sourceAlpha = var(source.get() >> 24u);
    auto interpolates = var(select(
        isMode(pixels.mode, BlendMode::copy)
            || (isMode(pixels.mode, BlendMode::normal) && sourceAlpha.get() == 255u),
        1u,
        0u));
    auto scaledAlpha = var(multiplyRounding(sourceAlpha.get(), m.get()));
    auto result = var(unsignedInteger(0u));

    for (auto shift: {0u, 8u, 16u, 24u})
    {
        auto s = var((source.get() >> shift) & 255u);
        auto d = var((destination.get() >> shift) & 255u);
        auto interpolated = var((((s.get() * m.get() * 257u) >> 8u)
                                 + ((d.get() * (255u - m.get()) * 257u) >> 8u) + 2u)
                                >> 8u);
        auto over = var(multiplyRounding(s.get(), m.get())
                        + multiplyRounding(d.get(), 255u - scaledAlpha.get()));
        auto cleared = var(multiplyRounding(d.get(), 255u - m.get()));
        auto channel = var(select(
            isMode(pixels.mode, BlendMode::clear),
            cleared.get(),
            select(interpolates.get() != 0u, interpolated.get(), over.get())));
        result = result.get() | ((channel.get() & 255u) << shift);
    }

    return result.get();
}

UInt BlendKernelBase::fade(const UInt& pixel, const UInt& amount)
{
    auto result = var(unsignedInteger(0u));

    for (auto shift: {0u, 8u, 16u, 24u})
        result = result.get()
                 | (multiplyRounding((pixel >> shift) & 255u, amount) << shift);

    return result.get();
}

UInt BlendKernelBase::basicShadingBlend(const Pixels& pixels, const UInt& alpha)
{
    auto m = var(pixels.coverage);
    auto uncovered = var(255u - m.get());
    auto destination = var(pixels.destination);
    auto source = var(fade(pixels.source, alpha));
    auto beyondSource = var(255u - multiplyRounding(source.get() >> 24u, m.get()));
    auto result = var(unsignedInteger(0u));

    for (auto shift: {0u, 8u, 16u, 24u})
    {
        auto s = var((source.get() >> shift) & 255u);
        auto d = var((destination.get() >> shift) & 255u);
        auto copied =
            var((s.get() * m.get() + d.get() * uncovered.get() + 127u) / 255u);
        auto cleared = var(multiplyRounding(d.get(), uncovered.get()));
        auto over = var(multiplyRounding(s.get(), m.get())
                        + multiplyRounding(d.get(), beyondSource.get()));
        auto channel = var(select(isMode(pixels.mode, BlendMode::copy),
                                  copied.get(),
                                  select(isMode(pixels.mode, BlendMode::clear),
                                         cleared.get(),
                                         over.get())));
        result = result.get() | ((channel.get() & 255u) << shift);
    }

    return result.get();
}

UInt BlendKernelBase::advancedShadingBlend(const Pixels& pixels, const UInt& alpha)
{
    auto mode = var(pixels.mode);
    auto coverage = var(pixels.coverage);
    auto destination = var(pixels.destination);
    auto source = var(fade(pixels.source, alpha));
    auto result = var(destination.get());

    auto isSourceIn = var(isMode(mode.get(), BlendMode::sourceIn));
    auto isDestinationOver = var(isMode(mode.get(), BlendMode::destinationOver));
    auto roundsOnce = var(isSourceIn.get() || isDestinationOver.get()
                          || isMode(mode.get(), BlendMode::sourceOut));
    auto keepsCoverage = var(isMode(mode.get(), BlendMode::destinationIn)
                             || isMode(mode.get(), BlendMode::destinationAtop));

    auto drawRoundedOnce = [&]
    {
        auto destinationAlpha = var(destination.get() >> 24u);
        auto share = var(select(isSourceIn.get(),
                                destinationAlpha.get(),
                                255u - destinationAlpha.get()));
        auto sourceShare = var(multiplyRounding(share.get(), coverage.get()));
        auto destinationShare =
            var(select(isDestinationOver.get(), 255u, 255u - coverage.get()));
        auto packed = var(unsignedInteger(0u));

        for (auto shift: {0u, 8u, 16u, 24u})
        {
            auto s = (source.get() >> shift) & 255u;
            auto d = (destination.get() >> shift) & 255u;
            auto channel = var(
                (s * sourceShare.get() + d * destinationShare.get() + 127u) / 255u);
            packed = packed.get() | ((channel.get() & 255u) << shift);
        }

        result = packed.get();
    };

    auto drawAsBlend = [&]
    {
        auto faded = var(fade(source.get(), coverage.get()));
        auto drawn = var(select(keepsCoverage.get(), source.get(), faded.get()));
        auto covered = var(select(keepsCoverage.get(), coverage.get(), 255u));
        result = advancedBlend(
            {destination.get(), drawn.get(), covered.get(), mode.get()});
    };

    ifThen(roundsOnce.get(), drawRoundedOnce, drawAsBlend);
    return result.get();
}

BlendKernelBase::Channels BlendKernelBase::channelsOf(const Pixels& pixels)
{
    auto coverage = var(toInt(pixels.coverage));

    auto channelOf = [&](const UInt& pixel, int channel)
    {
        auto byte = var(toInt((pixel >> (unsigned) (8 * channel)) & 255u));
        return byte.get();
    };

    auto everyChannel = [](auto&& function)
    {
        return std::array<Int, channelCount> {
            function(0), function(1), function(2), function(3)};
    };

    auto destination =
        everyChannel([&](int c) { return channelOf(pixels.destination, c); });
    auto source = everyChannel([&](int c) { return channelOf(pixels.source, c); });
    auto fade = [&](int c)
    {
        auto faded = var(multiplyRounding(source[c], coverage.get()));
        return faded.get();
    };

    return {destination, source, everyChannel(fade)};
}

UInt BlendKernelBase::advancedBlend(const Pixels& pixels)
{
    auto mode = var(pixels.mode);
    auto result = var(pixels.destination);
    auto held =
        Pixels {pixels.destination, pixels.source, pixels.coverage, mode.get()};
    auto channels = channelsOf(held);
    auto separable =
        isModeWithin(mode.get(), BlendMode::multiply, BlendMode::exclusion);
    auto hsl = isModeWithin(mode.get(), BlendMode::hue, BlendMode::luminosity);

    auto drawsHsl = [&] { result = hslBlend(held, channels); };
    auto drawsPorterDuff = [&] { result = porterDuffBlend(held, channels); };
    auto drawsSeparable = [&] { result = separableBlend(held, channels); };
    auto drawsOther = [&] { ifThen(hsl, drawsHsl, drawsPorterDuff); };
    ifThen(separable, drawsSeparable, drawsOther);

    return result.get();
}

UInt BlendKernelBase::porterDuffBlend(const Pixels& pixels, const Channels& channels)
{
    const auto& mode = pixels.mode;
    auto coverage = var(toInt(pixels.coverage));
    auto uncovered = var(255 - coverage.get());
    auto beyond = var(255 - channels.destinationAlpha());
    auto fadedAlpha = channels.fadedAlpha();

    auto isOutside =
        isMode(mode, BlendMode::sourceOut) || isMode(mode, BlendMode::exclusiveOr);
    auto share = var(select(isOutside, beyond.get(), channels.destinationAlpha()));
    auto coveredShare = var(multiplyRounding(share.get(), coverage.get()));
    auto sumAlpha = var(min(fadedAlpha + channels.destinationAlpha(), 255));

    auto isWithin =
        var(isMode(mode, BlendMode::sourceIn) || isMode(mode, BlendMode::sourceOut)
            || ((isMode(mode, BlendMode::sourceAtop)
                 || isMode(mode, BlendMode::exclusiveOr))
                && channels.sourceAlpha() == 255));
    auto result = var(unsignedInteger(0u));

    for (auto c = 0; c < channelCount; ++c)
    {
        const auto& s = channels.source[c];
        const auto& d = channels.destination[c];
        const auto& faded = channels.faded[c];
        auto channel = var(integer(0));

        auto mix = [&](const Int& sourceShare, const Int& destinationShare)
        { return divideBy255(faded * sourceShare + d * destinationShare + 127); };

        auto drawIn = [&](BlendMode named, const Int& value)
        { ifThen(isMode(mode, named), [&] { channel = value; }); };

        auto drawWithin = [&]
        {
            channel = multiplyRounding(s, coveredShare.get())
                      + multiplyRounding(d, uncovered.get());
        };

        auto drawOutside = [&]
        {
            channel = mix(share.get(), 255 - fadedAlpha);
            drawIn(BlendMode::destinationOver, mix(beyond.get(), integer(255)));
            drawIn(BlendMode::destinationIn,
                   multiplyRounding(d, fadedAlpha + uncovered.get()));
            drawIn(BlendMode::destinationOut, multiplyRounding(d, 255 - fadedAlpha));
            drawIn(BlendMode::destinationAtop,
                   mix(beyond.get(), fadedAlpha + uncovered.get()));
            drawIn(
                BlendMode::plusDarker,
                max(sumAlpha.get()
                        - ((fadedAlpha - faded) + (channels.destinationAlpha() - d)),
                    0));
            drawIn(BlendMode::plusLighter, min(faded + d, 255));
        };

        ifThen(isWithin.get(), drawWithin, drawOutside);
        result =
            result.get() | ((toUInt(channel.get()) & 255u) << (unsigned) (8 * c));
    }

    return result.get();
}

// The products of three bytes and the soft light change stay below 2^25.
// Divisors are kept off zero where their quotient is not used.
Int BlendKernelBase::overlapOf(const Channels& channels,
                               int channel,
                               const UInt& mode)
{
    const auto& s = channels.faded[channel];
    const auto& d = channels.destination[channel];
    const auto& sourceAlpha = channels.fadedAlpha();
    const auto& destinationAlpha = channels.destinationAlpha();

    auto both = var(sourceAlpha * destinationAlpha);
    auto sourceShare = var(s * destinationAlpha);
    auto destinationShare = var(d * sourceAlpha);
    auto product = var(s * d);
    auto multiplied = product.get() * 2;
    auto screened = both.get() - (destinationAlpha - d) * (sourceAlpha - s) * 2;
    auto overlap = var(product.get());

    auto overlapIn = [&](BlendMode named, auto&& value)
    { ifThen(isMode(mode, named), [&] { overlap = value(); }); };

    overlapIn(
        BlendMode::screen,
        [&] { return sourceShare.get() + destinationShare.get() - product.get(); });
    overlapIn(BlendMode::overlay,
              [&]
              { return select(d * 2 <= destinationAlpha, multiplied, screened); });
    overlapIn(BlendMode::darken,
              [&] { return min(sourceShare.get(), destinationShare.get()); });
    overlapIn(BlendMode::lighten,
              [&] { return max(sourceShare.get(), destinationShare.get()); });
    overlapIn(BlendMode::colorDodge,
              [&]
              {
                  auto quotient =
                      var(divideNonNegative(destinationShare.get() * sourceAlpha,
                                            max(sourceAlpha - s, 1)));
                  return select(
                      d == 0,
                      integer(0),
                      select(s >= sourceAlpha, integer(255 * 255), quotient.get()));
              });
    overlapIn(
        BlendMode::colorBurn,
        [&]
        {
            auto darkness = var(destinationAlpha - d);
            auto quotient = var(divideNonNegative(
                max(darkness.get(), 0) * sourceAlpha * sourceAlpha, max(s, 1)));
            return select(
                darkness.get() <= 0,
                both.get(),
                select(s == 0, integer(-255 * 255), both.get() - quotient.get()));
        });
    overlapIn(BlendMode::softLight,
              [&]
              {
                  auto lightness = var(s * 2 - sourceAlpha);
                  auto change =
                      var(abs(lightness.get()) * d * (destinationAlpha - d));
                  auto roundedUp =
                      var(divideSigned(change.get() + destinationAlpha - 1,
                                       max(destinationAlpha, 1)));
                  return select(destinationAlpha == 0,
                                integer(0),
                                destinationShare.get()
                                    + select(lightness.get() < 0,
                                             -roundedUp.get(),
                                             roundedUp.get()));
              });
    overlapIn(BlendMode::hardLight,
              [&]
              { return select(s * 2 <= sourceAlpha + 1, multiplied, screened); });
    overlapIn(BlendMode::difference,
              [&] { return abs(sourceShare.get() - destinationShare.get()); });
    overlapIn(
        BlendMode::exclusion,
        [&]
        { return sourceShare.get() + destinationShare.get() - product.get() * 2; });

    return overlap.get();
}

UInt BlendKernelBase::separableBlend(const Pixels& pixels, const Channels& channels)
{
    const auto& sourceAlpha = channels.fadedAlpha();
    const auto& destinationAlpha = channels.destinationAlpha();
    auto result = var(pixels.destination);

    auto draw = [&]
    {
        auto alpha = var(sourceAlpha + destinationAlpha
                         - multiplyRounding(sourceAlpha, destinationAlpha));
        auto limit = var(select(
            isMode(pixels.mode, BlendMode::colorDodge), alpha.get(), integer(255)));
        auto packed = var(toUInt(alpha.get()) << 24u);

        for (auto c = 0; c < alphaChannel; ++c)
        {
            auto apart = var(channels.faded[c] * (255 - destinationAlpha)
                             + channels.destination[c] * (255 - sourceAlpha));
            auto sum = var(apart.get() + overlapOf(channels, c, pixels.mode));
            auto channel =
                var(min(divideBy255(max(sum.get(), 0) + 127), limit.get()));
            packed = packed.get()
                     | ((toUInt(channel.get()) & 255u) << (unsigned) (8 * c));
        }

        result = packed.get();
    };

    ifThen(sourceAlpha != 0, draw);
    return result.get();
}

UInt BlendKernelBase::hslBlend(const Pixels& pixels, const Channels& channels)
{
    const auto& mode = pixels.mode;
    const auto& sourceAlpha = channels.fadedAlpha();
    const auto& destinationAlpha = channels.destinationAlpha();
    auto result = var(pixels.destination);

    // The ratio is below 2^25 and at most 2^16 times numerator / value.
    auto scaleByRatio =
        [&](const Int& value, const Int& numerator, const Int& denominator)
    {
        auto ratio = var(divideSigned(
            numerator << 16, select(denominator == 0, integer(1), denominator)));
        auto scaled = var(select(
            denominator == 0, integer(0), (value * ratio.get() + (1 << 15)) >> 16));
        return scaled.get();
    };

    auto draw = [&]
    {
        auto within = [&](const Int& value, const Int& limit)
        {
            auto held = var(min(value, limit));
            return held.get();
        };
        auto source = perPrimary([&](int c)
                                 { return within(channels.faded[c], sourceAlpha); });
        auto destination = perPrimary(
            [&](int c)
            { return within(channels.destination[c], destinationAlpha); });

        auto fadedBy = [&](const Primaries& colour, const Int& amount)
        {
            return perPrimary(
                [&](int c)
                {
                    auto faded = var(multiplyRounding(colour[c], amount));
                    return faded.get();
                });
        };
        auto sourceOverlap = fadedBy(source, destinationAlpha);
        auto destinationOverlap = fadedBy(destination, sourceAlpha);
        auto bothAlphas = var(multiplyRounding(sourceAlpha, destinationAlpha));

        auto isHue = var(isMode(mode, BlendMode::hue));
        auto stretches = var(isHue.get() || isMode(mode, BlendMode::saturation));
        auto isLuminosity = var(isMode(mode, BlendMode::luminosity));
        auto takesSource = var(isHue.get() || isMode(mode, BlendMode::color));

        auto chosen =
            [&](const Bool& condition, const Primaries& a, const Primaries& b)
        {
            return perPrimary(
                [&](int c)
                {
                    auto one = var(select(condition, a[c], b[c]));
                    return one.get();
                });
        };
        auto colour = chosen(takesSource.get(), sourceOverlap, destinationOverlap);
        auto other = chosen(takesSource.get(), destinationOverlap, sourceOverlap);
        auto reference =
            chosen(isLuminosity.get(), sourceOverlap, destinationOverlap);

        auto lowest = var(lowestOf(colour));
        auto range = var(highestOf(colour) - lowest.get());
        auto saturation = var(highestOf(other) - lowestOf(other));
        auto shaped = perPrimary(
            [&](int c)
            {
                auto stretched = scaleByRatio(
                    colour[c] - lowest.get(), saturation.get(), range.get());
                auto one = var(select(stretches.get(), stretched, colour[c]));
                return one.get();
            });

        auto shift = var(luminosityOf(
            perPrimary([&](int c) { return reference[c] - shaped[c]; })));
        auto shifted = perPrimary(
            [&](int c)
            {
                auto one = var(shaped[c] + shift.get());
                return one.get();
            });

        auto luminosity = var(luminosityOf(shifted));
        auto low = var(lowestOf(shifted));
        auto high = var(highestOf(shifted));
        auto packed =
            var(toUInt(sourceAlpha + destinationAlpha - bothAlphas.get()) << 24u);

        for (auto c = 0; c < alphaChannel; ++c)
        {
            auto channel = var(shifted[c]);
            auto scaleAround = [&](const Int& numerator, const Int& denominator)
            {
                channel = luminosity.get()
                          + scaleByRatio(channel.get() - luminosity.get(),
                                         numerator,
                                         denominator);
            };

            ifThen(low.get() < 0,
                   [&]
                   { scaleAround(luminosity.get(), luminosity.get() - low.get()); });
            ifThen(high.get() > bothAlphas.get(),
                   [&]
                   {
                       scaleAround(bothAlphas.get() - luminosity.get(),
                                   high.get() - luminosity.get());
                   });

            auto apart =
                var(divideBy255(source[c] * (255 - destinationAlpha)
                                + destination[c] * (255 - sourceAlpha) + 127));
            packed = packed.get()
                     | ((toUInt(apart.get() + channel.get()) & 255u)
                        << (unsigned) (8 * c));
        }

        result = packed.get();
    };

    ifThen(sourceAlpha != 0, draw);
    return result.get();
}

UInt BlendKernelBase::advancedLayerBlend(const Pixels& pixels)
{
    auto mode = var(pixels.mode);
    auto result = var(pixels.destination);
    auto held =
        Pixels {pixels.destination, pixels.source, pixels.coverage, mode.get()};
    auto channels = channelsOf(held);
    auto separable =
        isModeWithin(mode.get(), BlendMode::multiply, BlendMode::exclusion);

    auto drawsSeparable = [&] { result = separableLayerBlend(held, channels); };
    auto drawsPorterDuff = [&] { result = porterDuffLayerBlend(held, channels); };
    ifThen(separable, drawsSeparable, drawsPorterDuff);

    return result.get();
}

UInt BlendKernelBase::advancedLanding(const Pixels& pixels,
                                      const UInt& alpha,
                                      const UInt& byLayerRule)
{
    auto result = var(pixels.destination);
    auto asLayer = [&] { result = advancedLayerBlend(pixels); };
    auto asShading = [&] { result = advancedShadingBlend(pixels, alpha); };
    ifThen(byLayerRule != 0u, asLayer, asShading);
    return result.get();
}

UInt BlendKernelBase::porterDuffLayerBlend(const Pixels& pixels,
                                           const Channels& channels)
{
    const auto& mode = pixels.mode;
    const auto& destinationAlpha = channels.destinationAlpha();
    const auto& fadedAlpha = channels.fadedAlpha();

    auto isIn = var(isMode(mode, BlendMode::sourceIn));
    auto isAtop = var(isMode(mode, BlendMode::sourceAtop));
    auto roundsOnce = var(isIn.get() || isMode(mode, BlendMode::sourceOut));
    auto sourceShare = var(select(
        isIn.get() || isAtop.get(), destinationAlpha, 255 - destinationAlpha));
    auto destinationShare =
        var(select(roundsOnce.get(),
                   255 - toInt(pixels.coverage),
                   select(isAtop.get(),
                          255 - fadedAlpha,
                          select(isMode(mode, BlendMode::destinationAtop),
                                 fadedAlpha,
                                 integer(255)))));
    auto result = var(unsignedInteger(0u));

    for (auto c = 0; c < channelCount; ++c)
    {
        auto fromSource = var(channels.faded[c] * sourceShare.get());
        auto fromDestination = var(channels.destination[c] * destinationShare.get());
        auto together = divideBy255(fromSource.get() + fromDestination.get() + 127);
        auto apart = divideBy255(fromSource.get() + 127)
                     + divideBy255(fromDestination.get() + 127);
        auto channel = var(select(roundsOnce.get(), together, apart));
        result =
            result.get() | ((toUInt(channel.get()) & 255u) << (unsigned) (8 * c));
    }

    return result.get();
}

// Every term stays below 2^26.
UInt BlendKernelBase::separableLayerBlend(const Pixels& pixels,
                                          const Channels& channels)
{
    const auto& mode = pixels.mode;
    const auto& sourceAlpha = channels.fadedAlpha();
    const auto& destinationAlpha = channels.destinationAlpha();
    auto result = var(pixels.destination);

    auto divideHalfToEven = [&](const Int& numerator, const Int& denominator)
    {
        auto quotient = var(divideNonNegative(numerator, denominator));
        auto twiceRest = var((numerator - quotient.get() * denominator) * 2);
        auto isOdd = (toUInt(quotient.get()) & 1u) != 0u;
        auto roundsUp = twiceRest.get() > denominator
                        || (twiceRest.get() == denominator && isOdd);
        auto rounded =
            var(quotient.get() + select(roundsUp, integer(1), integer(0)));
        return rounded.get();
    };

    auto apartOf = [&](int c)
    {
        return channels.faded[c] * (255 - destinationAlpha)
               + channels.destination[c] * (255 - sourceAlpha);
    };

    auto draw = [&]
    {
        auto isMultiply = var(isMode(mode, BlendMode::multiply));
        auto isBurn = var(isMode(mode, BlendMode::colorBurn));
        auto both = var(sourceAlpha * destinationAlpha);
        auto alpha = var(sourceAlpha + destinationAlpha
                         - multiplyRounding(sourceAlpha, destinationAlpha));
        auto limit = var(
            select(isMode(mode, BlendMode::colorDodge), alpha.get(), integer(255)));

        auto alphaApart = var(apartOf(alphaChannel));
        auto multipliedAlpha =
            divideBy255(alphaApart.get() + 127) + divideBy255(both.get() + 127);
        auto hardLitAlpha = min(
            divideBy255(alphaApart.get() + both.get()
                        + select(sourceAlpha <= 1, both.get(), integer(0)) + 127),
            255);
        auto drawnAlpha = var(select(
            isMultiply.get(),
            multipliedAlpha,
            select(isMode(mode, BlendMode::hardLight), hardLitAlpha, alpha.get())));
        auto packed = var((toUInt(drawnAlpha.get()) & 255u) << 24u);

        for (auto c = 0; c < alphaChannel; ++c)
        {
            const auto& s = channels.faded[c];
            const auto& d = channels.destination[c];
            auto apart = var(apartOf(c));
            auto sum = var(apart.get() + overlapOf(channels, c, mode));

            auto dodge = [&]
            {
                auto numerator = var(d * sourceAlpha * sourceAlpha);
                auto denominator = var(max(sourceAlpha - s, 1));
                sum = apart.get()
                      + divideHalfToEven(numerator.get(), denominator.get());
            };
            ifThen(isMode(mode, BlendMode::colorDodge) && d != 0 && s < sourceAlpha,
                   dodge);

            auto burn = [&]
            {
                auto divisor = var(max(s, 1));
                auto shade = var((destinationAlpha - d) * sourceAlpha * sourceAlpha);
                auto halfDown = divideNonNegative(
                    shade.get() * 2 + divisor.get() - 1, divisor.get() * 2);
                auto burned = var(apart.get() + both.get() - halfDown);
                auto rest =
                    shade.get()
                    - divideNonNegative(shade.get(), divisor.get()) * divisor.get();
                auto shadeIsHalf = var(rest * 2 == divisor.get());
                auto roundsDown =
                    var(burned.get() == 128 || burned.get() == 64 * 255 + 128
                        || burned.get() == 128 * 255 + 128);
                sum = burned.get()
                      - select(shadeIsHalf.get() && roundsDown.get(),
                               integer(1),
                               integer(0));
            };
            ifThen(isBurn.get() && destinationAlpha > d && s != 0, burn);

            auto soften = [&]
            {
                auto squared = var(d * d);
                auto divisor = var(max(destinationAlpha, 1));
                auto change =
                    var(d - divideHalfToEven(squared.get(), divisor.get()));
                sum = apart.get() + d * sourceAlpha
                      + (s * 2 - sourceAlpha) * change.get();
            };
            ifThen(isMode(mode, BlendMode::softLight) && destinationAlpha != 0,
                   soften);

            auto rounded = min(divideBy255(max(sum.get(), 0) + 127), limit.get());
            auto multiplied =
                divideBy255(apart.get() + 127) + multiplyRounding(s, d);
            auto channel = var(select(isMultiply.get(), multiplied, rounded));
            packed = packed.get()
                     | ((toUInt(channel.get()) & 255u) << (unsigned) (8 * c));
        }

        result = packed.get();
    };

    ifThen(sourceAlpha != 0, draw);
    return result.get();
}

BlendArithmeticKernel::BlendArithmeticKernel()
{
    compile();
}

void BlendArithmeticKernel::define()
{
    auto i = var(threadId());
    ifThen(i.get() >= count, [&] { returnEarly(); });

    auto operand = [&](unsigned word)
    {
        auto value = var(operands[i.get() * (unsigned) operandWords + word]);
        return value.get();
    };
    auto pixels = Pixels {operand(0u), operand(1u), operand(2u), operand(3u)};

    auto drawBasic = [&] { write(results, i.get(), basicBlend(pixels)); };
    auto drawAdvanced = [&] { write(results, i.get(), advancedBlend(pixels)); };
    ifThen(isBasic(pixels.mode), drawBasic, drawAdvanced);
}

ShadingArithmeticKernel::ShadingArithmeticKernel()
{
    compile();
}

void ShadingArithmeticKernel::define()
{
    auto i = var(threadId());
    ifThen(i.get() >= count, [&] { returnEarly(); });

    auto operand = [&](unsigned word)
    {
        auto value = var(operands[i.get() * (unsigned) operandWords + word]);
        return value.get();
    };
    auto destination = operand(0u);
    auto source = operand(1u);
    auto alpha = operand(2u);
    auto pixels = Pixels {destination, source, operand(3u), operand(4u)};

    auto drawBasic = [&]
    { write(results, i.get(), basicShadingBlend(pixels, alpha)); };
    auto drawAdvanced = [&]
    { write(results, i.get(), advancedShadingBlend(pixels, alpha)); };
    ifThen(isBasic(pixels.mode), drawBasic, drawAdvanced);
}

LayerArithmeticKernel::LayerArithmeticKernel()
{
    compile();
}

void LayerArithmeticKernel::define()
{
    auto i = var(threadId());
    ifThen(i.get() >= count, [&] { returnEarly(); });

    auto operand = [&](unsigned word)
    {
        auto value = var(operands[i.get() * (unsigned) operandWords + word]);
        return value.get();
    };
    auto destination = operand(0u);
    auto source = operand(1u);
    auto alpha = operand(2u);
    auto pixels = Pixels {destination, source, operand(3u), operand(4u)};
    auto byLayerRule = operand(5u);

    auto landBasic = [&]
    { write(results, i.get(), basicShadingBlend(pixels, alpha)); };
    auto landAsLayer = [&] { write(results, i.get(), advancedLayerBlend(pixels)); };
    auto landAsShading = [&]
    { write(results, i.get(), advancedShadingBlend(pixels, alpha)); };
    auto landAdvanced = [&]
    { ifThen(byLayerRule != 0u, landAsLayer, landAsShading); };
    ifThen(isBasic(pixels.mode), landBasic, landAdvanced);
}

namespace
{
template <typename Kernel>
Vector<std::uint32_t> runArithmetic(Backend backend,
                                    const Vector<std::uint32_t>& operands)
{
    auto cases = operands.size() / Kernel::operandWords;
    auto results = Vector<std::uint32_t> {};
    results.resize(cases, 0u);

    if (cases == 0)
        return results;

    auto kernel = Kernel {};
    kernel.count = (unsigned) cases;

    if (backend == Backend::executor)
    {
        auto executor = CpuCompute::Executor {kernel};
        auto bindings = CpuCompute::Bindings {};
        bindings.set(kernel.operands,
                     std::span<const std::uint32_t> {operands.data(),
                                                     (std::size_t) operands.size()});
        bindings.set(
            kernel.results,
            std::span<std::uint32_t> {results.data(), (std::size_t) results.size()});
        executor.dispatch(bindings, cases);
        return results;
    }

    auto& device = Device::shared();
    kernel.prepare(device);
    auto operandBuffer = device.makeBuffer(4 * operands.size());
    operandBuffer.update(operands.data(), 4 * operands.size());
    auto resultBuffer = device.makeBuffer(4 * results.size());
    auto commands = device.makeCommandBuffer();

    {
        auto pass = commands.beginCompute("blend arithmetic");
        kernel.operands = operandBuffer;
        kernel.results = resultBuffer;
        pass.dispatch(kernel, cases);
    }

    commands.commit();
    resultBuffer.read(results.data(), 4 * results.size());
    return results;
}
} // namespace

Vector<std::uint32_t> runBlendArithmetic(Backend backend,
                                         const Vector<std::uint32_t>& operands)
{
    return runArithmetic<BlendArithmeticKernel>(backend, operands);
}

Vector<std::uint32_t> runShadingArithmetic(Backend backend,
                                           const Vector<std::uint32_t>& operands)
{
    return runArithmetic<ShadingArithmeticKernel>(backend, operands);
}

Vector<std::uint32_t> runLayerArithmetic(Backend backend,
                                         const Vector<std::uint32_t>& operands)
{
    return runArithmetic<LayerArithmeticKernel>(backend, operands);
}
} // namespace eacp::CanvasGPU
