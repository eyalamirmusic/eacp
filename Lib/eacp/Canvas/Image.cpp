#include "Image.h"

#include <algorithm>
#include <cmath>

namespace eacp::Canvas
{
namespace
{
constexpr auto columnShareBias = 1.0 / 32768.0;
constexpr auto firstRowShareBias = 1.0 / 16777216.0;
constexpr auto rowsKeptAroundClip = 16;
constexpr auto cropTolerance = 1.0 / 256.0;

double scaleOf(double size, int samples)
{
    return (float) (size / samples);
}
} // namespace

ImageAxis columnsOf(int width, int height, const Rect& rect)
{
    return {width, rect.x, rect.width, scaleOf(rect.height, height)};
}

ImageAxis rowsOf(int width, int height, const Rect& rect)
{
    return {height, rect.y, rect.height, scaleOf(rect.width, width)};
}

SampledRange sampledBy(const Vector<ImageTap>& taps)
{
    auto range = SampledRange {taps[0].sample, taps[0].sample};

    for (const auto& tap: taps)
    {
        range.first = std::min({range.first, tap.sample, tap.neighbour});
        range.last = std::max({range.last, tap.sample, tap.neighbour});
    }

    return range;
}

ImageAxis::ImageAxis(int samplesToUse,
                     double startToUse,
                     double sizeToUse,
                     double otherScale)
    : samples(samplesToUse)
    , size(sizeToUse)
    , wantedStart(startToUse)
    , start((float) startToUse)
    , scale(scaleOf(sizeToUse, samplesToUse))
    , kept {0, samplesToUse}
{
    auto inverseArea = 1.0 / product(scale, otherScale);
    samplesPerPixel = product(otherScale, inverseArea);
    firstSamplePosition = -product(start, samplesPerPixel);
}

void ImageAxis::setBottom(double bottom)
{
    auto unit = product(size, 1.0 / size);
    auto top = bottom + size;
    startError = std::max(0.0, top - (bottom + product(size, unit)));
}

bool ImageAxis::isValid() const
{
    return scale > 0.0 && std::isfinite(start) && std::isfinite(scale)
           && std::isfinite(samplesPerPixel) && std::isfinite(firstSamplePosition);
}

bool ImageAxis::startsInside(int pixel) const
{
    return pixel < start && start < pixel + 1.0;
}

bool ImageAxis::endsBefore(int pixel) const
{
    return pixel + 1 > getEnd();
}

std::int64_t ImageAxis::positionWithinKept(int pixel) const
{
    auto keptStart = start + product(kept.first, scale) + startError;
    return toPosition(product(pixel + 0.5, samplesPerPixel)
                      - product(keptStart, samplesPerPixel));
}

bool ImageAxis::isWhole() const
{
    return isUnscaled() && wantedStart == std::floor(wantedStart);
}

std::array<int, 2> ImageAxis::pixelsWithin(int low, int high) const
{
    auto within = [&](double position)
    { return (int) std::clamp(position, (double) low, (double) high); };
    return {within(std::floor(start)), within(std::ceil(getEnd()))};
}

int ImageAxis::SampleRange::clamped(std::int64_t sample) const
{
    return (int) std::clamp(sample, (std::int64_t) first, (std::int64_t) end - 1);
}

double ImageAxis::getEnd() const
{
    return start + product(scale, samples);
}

double ImageAxis::sampleAtEdge(int pixel) const
{
    return product(pixel, samplesPerPixel) + firstSamplePosition;
}

ImageAxis::SampleRange ImageAxis::rowsKeptFor(const std::array<int, 2>& pixels) const
{
    auto within = [&](double sample, int low, int high)
    { return (int) std::clamp(sample, (double) low, (double) high); };
    auto top =
        within(std::floor(sampleAtEdge(pixels[0]) + cropTolerance), 0, samples - 1);
    auto bottom =
        within(std::ceil(sampleAtEdge(pixels[1]) - cropTolerance), 1, samples);
    auto end = samples - bottom > rowsKeptAroundClip ? bottom : samples;
    auto cropsTop =
        top >= rowsKeptAroundClip && top + end - bottom > rowsKeptAroundClip;
    return {cropsTop ? top : 0, end};
}

Vector<ImageTap> ImageAxis::tapsFor(const std::array<int, 2>& pixels,
                                    Interpolation quality) const
{
    auto isFarReduced = samplesPerPixel >= leastNearestReduction;
    auto isNearest = quality == Interpolation::none || isFarReduced;
    auto first = toPosition(kept.first) + positionWithinKept(pixels[0]);
    auto step = toPosition(samplesPerPixel);
    auto taps = Vector<ImageTap> {};
    taps.reserve(pixels[1] - pixels[0]);

    for (auto pixel = pixels[0]; pixel < pixels[1]; ++pixel)
        taps.add(tapAt(pixel, first + step * (pixel - pixels[0]), isNearest));

    return taps;
}

ImageTap ImageAxis::tapAt(int pixel, std::int64_t position, bool isNearest) const
{
    if (pixel + 1 > getEnd())
        return {samples - 1, samples - 1, 0};

    if (pixel < start)
        return {0, 0, 0};

    auto sample = kept.clamped(position >> 32);
    auto neighbour = neighbourAt(position);

    if (isNearest || (isUnscaled() && neighbour.shift == smallestShift))
        return {sample, sample, 0};

    return {
        sample, kept.clamped((position >> 32) + neighbour.side), neighbour.shift};
}

Vector<double> ImageAxis::sharesOf(const std::array<int, 2>& pixels) const
{
    auto end = getEnd();
    auto shares = Vector<double> {};
    shares.reserve(pixels[1] - pixels[0]);

    for (auto pixel = pixels[0]; pixel < pixels[1]; ++pixel)
    {
        auto covered = std::min(end, pixel + 1.0) - std::max(start, (double) pixel);
        shares.add(std::clamp(covered, 0.0, 1.0));
    }

    return shares;
}

std::optional<Rect> uprightRect(const Rect& rect, const Transform& transform)
{
    auto isUpright = transform.b == 0.0 && transform.c == 0.0 && transform.a > 0.0
                     && transform.d > 0.0;

    if (!isUpright)
        return std::nullopt;

    auto corner = transform.apply({rect.x, rect.y});
    return Rect {
        corner.x, corner.y, transform.a * rect.width, transform.d * rect.height};
}

int imageCoverage(double columnShare, double rowShare)
{
    if (columnShare == 1.0 && rowShare == 1.0)
        return 255;

    return (int) std::clamp(columnShare * rowShare * 256.0, 0.0, 255.0);
}

bool ImageSampler::canSample(const ImageView& image, const Rect& rect)
{
    return hasPixels(image) && columnsOf(image.width, image.height, rect).isValid()
           && rowsOf(image.width, image.height, rect).isValid();
}

bool ImageSampler::fitsPixels(const ImageView& image, const Rect& rect)
{
    return columnsOf(image.width, image.height, rect).isWhole()
           && rowsOf(image.width, image.height, rect).isWhole();
}

ImageSampler::ImageSampler(const ImageView& imageToUse,
                           const Rect& rect,
                           double bottom,
                           Interpolation quality,
                           const PixelBox& area,
                           const PixelBox& areaToKeep)
    : image(imageToUse, rect.width, rect.height, quality)
{
    auto across = columnsOf(imageToUse.width, imageToUse.height, rect);
    auto down = rowsOf(imageToUse.width, imageToUse.height, rect);
    auto columnRange = across.pixelsWithin(area.left, area.right);
    auto rowRange = down.pixelsWithin(area.top, area.bottom);
    whole = fitsPixels(imageToUse, rect);
    box = intersectBoxes({columnRange[0], rowRange[0], columnRange[1], rowRange[1]},
                         area);

    if (box == PixelBox {})
        return;

    columnShares = across.sharesOf(columnRange);
    rowShares = down.sharesOf(rowRange);

    if (down.startsInside(box.top))
        rowShares[0] -= firstRowShareBias;

    for (auto& share: columnShares)
        if (share < 1.0)
            share -= columnShareBias;

    auto reducedAcross = columnsOf(image.getWidth(), image.getHeight(), rect);
    auto reducedDown = rowsOf(image.getWidth(), image.getHeight(), rect);
    reducedDown.setBottom(bottom);
    reducedToPixels =
        image.isReduced() && reducedAcross.isWhole() && reducedDown.isWhole();

    if (!image.isReduced())
        reducedDown.cropToPixels(
            down.pixelsWithin(areaToKeep.top, areaToKeep.bottom));

    columns = reducedAcross.tapsFor(columnRange, quality);
    rows = reducedDown.tapsFor(rowRange, quality);

    auto columnsRead = sampledBy(columns);
    auto rowsRead = sampledBy(rows);
    sampleBox = {
        columnsRead.first, rowsRead.first, columnsRead.last + 1, rowsRead.last + 1};
    image.select({sampleBox.left, sampleBox.right},
                 {sampleBox.top, sampleBox.bottom});
    mixedRow.resize(sampleBox.right - sampleBox.left);
}

const Vector<Rgba8>& ImageSampler::premultiplied(int row, int rowToKeep)
{
    for (const auto& held: sourceRows)
        if (held.row == row)
            return held.pixels;

    auto& target = sourceRows[sourceRows[0].row == rowToKeep ? 1 : 0];
    target.row = row;
    image.read(row, target.pixels);
    return target.pixels;
}

void ImageSampler::setRow(int rowFromTop)
{
    const auto& tap = rows[rowFromTop - box.top];
    const auto& sample = premultiplied(tap.sample, tap.neighbour);
    currentShare = rowShares[rowFromTop - box.top];

    if (tap.shift == 0)
    {
        current = sample.data();
        return;
    }

    const auto& neighbour = premultiplied(tap.neighbour, tap.sample);

    for (auto i = 0; i < mixedRow.size(); ++i)
        mixedRow[i] = mixSamples(sample[i], neighbour[i], tap.shift);

    current = mixedRow.data();
}

Rgba8 ImageSampler::at(int x) const
{
    const auto& tap = columns[x - box.left];
    auto sample = current[tap.sample - sampleBox.left];

    if (tap.shift == 0)
        return sample;

    return mixSamples(sample, current[tap.neighbour - sampleBox.left], tap.shift);
}

int ImageSampler::coverageAt(int x) const
{
    return imageCoverage(columnShares[x - box.left], currentShare);
}
} // namespace eacp::Canvas
