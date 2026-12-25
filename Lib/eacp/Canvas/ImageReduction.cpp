#include "ImageReduction.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace eacp::Canvas
{
namespace
{
constexpr auto weightShift = 14;
constexpr auto wholeWeight = 1 << weightShift;
constexpr auto wholeSizeTolerance = 1.0 / 256.0;
constexpr auto leastReduction = 0.995;
constexpr auto lanczosLobes = 2.0;

std::uint8_t premultiplyChannel(int channel, int alpha)
{
    return (std::uint8_t) ((channel * alpha + 127) / 255);
}

std::uint8_t averageByte(int weightedSum)
{
    return (std::uint8_t) std::clamp(
        (weightedSum + wholeWeight / 2) >> weightShift, 0, 255);
}

// sinc(x) * sinc(x / 2), below two lobes.
double lanczos(double x)
{
    if (x == 0.0)
        return 1.0;

    if (std::abs(x) >= lanczosLobes)
        return 0.0;

    auto angle = x * (std::numbers::pi / 2.0);
    auto sine = std::sin(angle);
    return sine * sine * std::cos(angle) / (angle * angle);
}

Rgba8 withAlphaOfLargest(Rgba8 pixel)
{
    return {
        pixel.r, pixel.g, pixel.b, std::max({pixel.r, pixel.g, pixel.b, pixel.a})};
}

Rgba8 premultiplied(const std::uint8_t* straight)
{
    auto alpha = (int) straight[3];
    return {premultiplyChannel(straight[0], alpha),
            premultiplyChannel(straight[1], alpha),
            premultiplyChannel(straight[2], alpha),
            (std::uint8_t) alpha};
}
} // namespace

bool hasPixels(const ImageView& image)
{
    return image.pixels != nullptr && image.width > 0 && image.height > 0
           && image.bytesPerRow / 4 >= image.width;
}

Rgba8 premultipliedPixel(const ImageView& image, int column, int row)
{
    return premultiplied(image.pixels + (std::ptrdiff_t) row * image.bytesPerRow
                         + (std::ptrdiff_t) column * 4);
}

int reducedSampleCount(int samples, double size, Interpolation quality)
{
    if (quality != Interpolation::medium && quality != Interpolation::high)
        return samples;

    if (size >= samples * leastReduction)
        return samples;

    return (int) std::max(1.0, std::ceil(size - wholeSizeTolerance));
}

AxisReduction::AxisReduction(int samplesToUse,
                             int reducedSamplesToUse,
                             Interpolation quality,
                             const std::array<int, 2>& range)
    : samples(samplesToUse)
    , reducedSamples(reducedSamplesToUse)
    , firstReduced(range[0])
{
    spans.reserve(range[1] - range[0]);

    if (quality != Interpolation::high || reducedSamples == 1)
    {
        for (auto reduced = range[0]; reduced < range[1]; ++reduced)
            addBox(reduced);

        return;
    }

    auto inverse = (reducedSamples - 1.0) / (samples - 1.0);
    auto step = 1.0 / inverse;
    auto centre = 0.0;

    for (auto reduced = 0; reduced < range[1]; ++reduced)
    {
        if (reduced >= range[0])
            addLanczos(centre, step, inverse);

        centre += step;
    }
}

void AxisReduction::addBox(int reducedSample)
{
    auto low = (std::int64_t) reducedSample * samples;
    auto high = low + samples;
    auto first = (low + reducedSamples - 1) / reducedSamples - 1;
    auto last = high / reducedSamples;
    auto missing = wholeWeight;
    taps.clear();

    for (auto tap = first; tap <= last; ++tap)
    {
        auto covered = std::max((std::int64_t) 0,
                                std::min(high, (tap + 1) * reducedSamples)
                                    - std::max(low, tap * reducedSamples));
        auto weight =
            (int) ((covered * wholeWeight * 2 + samples) / (samples * 2LL));
        taps.add(weight);
        missing -= weight;
    }

    taps[taps.size() / 2] += missing;
    addSpan((int) first);
}

void AxisReduction::addLanczos(double centre, double step, double inverse)
{
    auto reach = lanczosLobes * step;
    auto first = (int) std::ceil(centre - reach);
    auto distance = (first - centre) * inverse;
    auto nearestDistance = std::abs(distance);
    auto nearest = 0;
    auto isTied = false;
    kernel.clear();

    for (auto tap = first; tap <= centre + reach; ++tap)
    {
        auto size = std::abs(distance);

        if (size <= nearestDistance)
        {
            isTied = size == nearestDistance && !kernel.empty();
            nearest = isTied ? nearest : kernel.size();
            nearestDistance = size;
        }

        kernel.add(lanczos(distance));
        distance += inverse;
    }

    if (!isTied)
        kernel[nearest] = 1.0;

    auto sum = 0.0;

    for (auto value: kernel)
        sum += value;

    auto missing = wholeWeight;
    taps.clear();

    for (auto value: kernel)
    {
        auto weight = (int) std::floor(value / sum * wholeWeight + 0.5);
        taps.add(weight);
        missing -= weight;
    }

    auto missingFromNext = isTied ? missing / 2 : 0;
    taps[nearest] += missing - missingFromNext;

    if (isTied)
        taps[nearest + 1] += missingFromNext;

    addSpan(first);
}

void AxisReduction::addSpan(int firstTap)
{
    auto within = [&](int tap) { return std::clamp(tap, 0, samples - 1); };
    auto first = within(firstTap);
    auto last = within(firstTap + taps.size() - 1);
    auto span = SampleSpan {first, last - first + 1, weights.size()};
    weights.resize(weights.size() + span.count);

    for (auto i = 0; i < taps.size(); ++i)
    {
        auto& weight = weights[span.firstWeight + within(firstTap + i) - first];
        weight = (std::int16_t) (weight + taps[i]);
    }

    spans.add(span);
}

const SampleSpan& AxisReduction::spanOf(int reducedSample) const
{
    return spans[reducedSample - firstReduced];
}

const std::int16_t* AxisReduction::weightsOf(const SampleSpan& span) const
{
    return weights.data() + span.firstWeight;
}

std::array<int, 2> AxisReduction::samplesRead() const
{
    const auto& last = spans.back();
    return {spans.front().first, last.first + last.count};
}

int AxisReduction::largestSpan() const
{
    auto largest = 0;

    for (const auto& span: spans)
        largest = std::max(largest, span.count);

    return largest;
}

ImageRows::ImageRows(const ImageView& imageToUse,
                     double width,
                     double height,
                     Interpolation qualityToUse)
    : image(imageToUse)
    , quality(qualityToUse)
    , reducedWidth(reducedSampleCount(image.width, width, quality))
    , reducedHeight(reducedSampleCount(image.height, height, quality))
{
}

void ImageRows::select(const std::array<int, 2>& columnsToRead,
                       const std::array<int, 2>& rowsToRead)
{
    columns = columnsToRead;
    sourceColumns = columnsToRead;
    sourceRows = rowsToRead;

    if (reducedWidth != image.width)
    {
        across = AxisReduction {image.width, reducedWidth, quality, columns};
        sourceColumns = across.samplesRead();
        sourceRow.resize(sourceColumns[1] - sourceColumns[0]);
    }

    if (reducedHeight != image.height)
    {
        down = AxisReduction {image.height, reducedHeight, quality, rowsToRead};
        sourceRows = down.samplesRead();
        auto width = columns[1] - columns[0];
        heldRows.resize(down.largestSpan(), -1);
        heldPixels.resize(heldRows.size() * width);
        sums.resize(width * 4);
    }
}

void ImageRows::read(int row, Vector<Rgba8>& target)
{
    target.resize(columns[1] - columns[0]);

    if (down.isActive())
        averageDown(row, target);
    else
        readAcross(row, target.data());

    if (raisesAlpha())
        for (auto& pixel: target)
            pixel = withAlphaOfLargest(pixel);
}

void ImageRows::readSource(int row, Vector<Rgba8>& target) const
{
    target.resize(sourceColumns[1] - sourceColumns[0]);
    premultiplySource(row, target.data());
}

void ImageRows::premultiplySource(int row, Rgba8* target) const
{
    const auto* source = image.pixels + (std::ptrdiff_t) row * image.bytesPerRow
                         + sourceColumns[0] * 4;

    for (auto i = 0; i < sourceColumns[1] - sourceColumns[0]; ++i, source += 4)
        target[i] = premultiplied(source);
}

void ImageRows::readAcross(int row, Rgba8* target)
{
    if (!across.isActive())
    {
        premultiplySource(row, target);
        return;
    }

    premultiplySource(row, sourceRow.data());

    for (auto column = columns[0]; column < columns[1]; ++column)
    {
        const auto& span = across.spanOf(column);
        const auto* weights = across.weightsOf(span);
        const auto* samples = sourceRow.data() + (span.first - sourceColumns[0]);
        auto r = 0;
        auto g = 0;
        auto b = 0;
        auto a = 0;

        for (auto i = 0; i < span.count; ++i)
        {
            auto weight = (int) weights[i];
            r += weight * samples[i].r;
            g += weight * samples[i].g;
            b += weight * samples[i].b;
            a += weight * samples[i].a;
        }

        *target++ = {averageByte(r), averageByte(g), averageByte(b), averageByte(a)};
    }
}

const Rgba8* ImageRows::heldRow(int row)
{
    auto slot = row % heldRows.size();
    auto* pixels = heldPixels.data() + slot * (columns[1] - columns[0]);

    if (heldRows[slot] != row)
    {
        readAcross(row, pixels);
        heldRows[slot] = row;
    }

    return pixels;
}

void ImageRows::averageDown(int row, Vector<Rgba8>& target)
{
    const auto& span = down.spanOf(row);
    const auto* weights = down.weightsOf(span);
    auto width = target.size();
    auto* channelSums = sums.data();
    std::fill(sums.begin(), sums.end(), 0);

    for (auto i = 0; i < span.count; ++i)
    {
        const auto* samples = heldRow(span.first + i);
        auto weight = (int) weights[i];

        for (auto x = 0; x < width; ++x)
        {
            channelSums[x * 4] += weight * samples[x].r;
            channelSums[x * 4 + 1] += weight * samples[x].g;
            channelSums[x * 4 + 2] += weight * samples[x].b;
            channelSums[x * 4 + 3] += weight * samples[x].a;
        }
    }

    for (auto x = 0; x < width; ++x)
        target[x] = {averageByte(channelSums[x * 4]),
                     averageByte(channelSums[x * 4 + 1]),
                     averageByte(channelSums[x * 4 + 2]),
                     averageByte(channelSums[x * 4 + 3])};
}
} // namespace eacp::Canvas
