#include "ImageCaster.h"
#include "TransformedImage.h"

#include <algorithm>
#include <cmath>

namespace eacp::Canvas
{
namespace
{
constexpr auto wholeShare = 32768;

bool isWholeNumber(double value)
{
    return value == std::floor(value);
}

bool cutsPixelWithin(double side, int low, int high)
{
    auto pixel = std::floor(side);
    return pixel != side && low <= pixel && pixel < high;
}

struct CasterSampling
{
    bool isCut = false;
    bool isNearest = false;
};

bool isNearestAcrossBoth(double acrossStep, double downStep)
{
    auto isCoarse = [](double step)
    { return step >= leastNearestReduction || step == 1.0; };
    return std::max(acrossStep, downStep) >= leastNearestReduction
           && isCoarse(acrossStep) && isCoarse(downStep);
}

Vector<ImageTap> casterTapsOf(const ImageAxis& axis,
                              int samples,
                              int pixels,
                              const CasterSampling& sampling)
{
    const auto& kept = axis.getKept();
    auto firstWithin = axis.positionWithinKept(0);
    auto first = toPosition(kept.first) + firstWithin;
    auto step = toPosition(axis.getSamplesPerPixel());
    auto stepsWholeSamples = step % (std::int64_t) oneSample == 0;
    auto leavesOutLeast = sampling.isCut && stepsWholeSamples;
    auto startsShort =
        firstWithin < toPosition(product(0.5, axis.getSamplesPerPixel()));
    auto tapAt = [&](int pixel) -> ImageTap
    {
        auto isAtEnd = axis.endsBefore(pixel);
        auto isAtStart = axis.startsAfter(pixel);

        if (sampling.isCut && isAtEnd)
            return {samples - 1, samples - 1, 0};

        if (sampling.isCut && isAtStart)
            return {0, 0, 0};

        auto position = first + step * pixel;
        auto sample = kept.clamped(position >> 32);
        auto [side, shift] = neighbourAt(position);
        auto isAlone = isAtEnd || isAtStart || (pixel == 0 && startsShort);

        if (sampling.isNearest || (!sampling.isCut && isAlone)
            || (leavesOutLeast && shift == smallestShift))
            return {sample, sample, 0};

        return {sample, kept.clamped((position >> 32) + side), shift};
    };

    auto taps = Vector<ImageTap> {};
    taps.reserve(pixels);

    for (auto pixel = 0; pixel < pixels; ++pixel)
        taps.add(tapAt(pixel));

    return taps;
}

Vector<ImageTap> unscaledTapsFrom(int firstSample, int pixels)
{
    auto taps = Vector<ImageTap> {};
    taps.reserve(pixels);

    for (auto sample = firstSample; sample < firstSample + pixels; ++sample)
        taps.add({sample, sample, 0});

    return taps;
}

Vector<int> columnSharesOf(const ImageAxis& axis, int pixels)
{
    auto shares = Vector<int> {};
    shares.reserve(pixels);

    for (auto share: axis.sharesOf({0, pixels}))
        shares.add((int) std::floor(share * wholeShare));

    return shares;
}

// The largest whole number of shares below the pixels that a distance covers, which
// is in samples with 32 bits of fraction.
double sharesBelow(std::int64_t distance, double pixelsPerSample)
{
    auto exactDistance = (double) distance;
    auto rounded = product(exactDistance, pixelsPerSample);
    auto leftByRounding = std::fma(exactDistance, pixelsPerSample, -rounded);
    auto shares = rounded / (oneSample / wholeShare);
    auto whole = std::floor(shares);
    return whole == shares && leftByRounding <= 0.0 ? whole - 1.0 : whole;
}

// The rows of an image of this many over `height` pixels from `start` on.
Vector<int> rowSharesOf(
    const ImageAxis& axis, int samples, double start, double height, int pixels)
{
    auto pixelsPerSample = (double) (float) (height / samples);
    auto samplesPerPixel = axis.getSamplesPerPixel();
    auto step = toPosition(samplesPerPixel);
    auto firstCentre = product(0.5, samplesPerPixel)
                       - product((double) (float) start, samplesPerPixel);
    auto first = (std::int64_t) std::clamp(
        std::trunc(firstCentre * oneSample), -largestPosition, largestPosition);
    auto end = toPosition(samples);
    auto imageEnd = start + std::min(height, product(pixelsPerSample, samples));
    auto shareAt = [&](int pixel)
    {
        auto isCutAtTop = axis.startsAfter(pixel);
        auto isCutAtBottom = pixel + 1 > imageEnd;

        if (!isCutAtTop && !isCutAtBottom)
            return wholeShare - 1;

        auto centre = first + step * pixel;
        auto toPixelEnd = centre + (step >> 1);
        auto fromPixelStart = end - (centre - (step >> 1));
        auto shares = isCutAtTop && isCutAtBottom
                          ? sharesBelow(toPixelEnd + fromPixelStart, pixelsPerSample)
                                - wholeShare
                          : sharesBelow(isCutAtTop ? toPixelEnd : fromPixelStart,
                                        pixelsPerSample);
        return (int) std::clamp(shares, 0.0, wholeShare - 1.0);
    };

    auto shares = Vector<int> {};
    shares.reserve(pixels);

    for (auto pixel = 0; pixel < pixels; ++pixel)
        shares.add(shareAt(pixel));

    return shares;
}

enum class LastSample
{
    itsAlpha,
    itsRed,
    alphaBefore
};

// Before the last sample, where a row is one sample wide.
constexpr auto paddingAlpha = std::uint8_t {0};

// The alpha of the samples that the taps read, a row at a time.
class CasterSamples
{
public:
    CasterSamples(const ImageRows& rowsToUse,
                  const Vector<ImageTap>& across,
                  const Vector<ImageTap>& down,
                  int lastRowToUse,
                  LastSample lastSample)
        : rows(rowsToUse)
        , lastColumn(rows.getWidth() - 1)
        , lastRow(lastRowToUse)
    {
        auto columnsRead = sampledBy(across);
        auto rowsRead = sampledBy(down);
        readsLast = columnsRead.last == lastColumn && rowsRead.last == lastRow;

        if (readsLast)
            columnsRead.first =
                std::min(columnsRead.first, std::max(lastColumn - 1, 0));

        firstColumn = columnsRead.first;
        rows.select({columnsRead.first, columnsRead.last + 1},
                    {rowsRead.first, rowsRead.last + 1});
        mixedRow.resize(columnsRead.last + 1 - firstColumn);

        if (readsLast)
            readLast(lastSample);
    }

    void setRow(const ImageTap& tap)
    {
        const auto& sample = rowOf(tap.sample, tap.neighbour);
        isLastRowAlone = readsLast && tap.sample == lastRow
                         && (tap.shift == 0 || tap.neighbour == lastRow);

        if (tap.shift == 0)
        {
            current = sample.data();
            return;
        }

        const auto& neighbour = rowOf(tap.neighbour, tap.sample);

        for (auto i = 0; i < mixedRow.size(); ++i)
            mixedRow[i] = mixByte(sample[i], neighbour[i], tap.shift);

        current = mixedRow.data();
    }

    int at(const ImageTap& tap, bool isCut) const
    {
        auto sample = current[tap.sample - firstColumn];

        if (tap.shift == 0)
            return sample;

        auto readsItsAlpha = isCut && isLastRowAlone && tap.neighbour == lastColumn
                             && tap.sample != lastColumn;
        auto neighbour =
            readsItsAlpha ? lastAlpha : current[tap.neighbour - firstColumn];
        return mixByte(sample, neighbour, tap.shift);
    }

private:
    struct AlphaRow
    {
        int row = -1;
        Vector<std::uint8_t> alpha;
    };

    void readLast(LastSample lastSample)
    {
        rows.read(lastRow, colours);
        auto last = colours.back();
        lastAlpha = last.a;
        lastRead = lastSample == LastSample::itsRed ? last.r : last.a;

        if (lastSample != LastSample::alphaBefore)
            return;

        if (lastColumn > 0)
            lastRead = colours[lastColumn - 1 - firstColumn].a;
        else if (lastRow > 0)
            lastRead = paddingAlpha;
    }

    const Vector<std::uint8_t>& rowOf(int row, int rowToKeep)
    {
        for (const auto& held: heldRows)
            if (held.row == row)
                return held.alpha;

        auto& target = heldRows[heldRows[0].row == rowToKeep ? 1 : 0];
        target.row = row;
        rows.read(row, colours);
        target.alpha.resize(colours.size());

        for (auto i = 0; i < colours.size(); ++i)
            target.alpha[i] = colours[i].a;

        if (readsLast && row == lastRow)
            target.alpha.back() = lastRead;

        return target.alpha;
    }

    ImageRows rows;
    int lastColumn = 0;
    int lastRow = 0;
    int firstColumn = 0;
    bool readsLast = false;
    bool isLastRowAlone = false;
    std::uint8_t lastAlpha = 0;
    std::uint8_t lastRead = 0;
    Vector<Rgba8> colours;
    std::array<AlphaRow, 2> heldRows;
    Vector<std::uint8_t> mixedRow;
    const std::uint8_t* current = nullptr;
};

// The parts of a pixel an image has to reach into it to cast from it, and that a side
// can be off a whole pixel without cutting through one.
constexpr auto leastCastingReach = 1.0 / 256.0;
constexpr auto leastCut = 1.0 / 512.0;

// What a sine or cosine is off by at a quarter turn, and more.
constexpr auto roundingError = 1.0e-9;

double distanceFromWhole(double value)
{
    return std::abs(value - std::round(value));
}

// `alphaAt` gives the alpha of a sample along the tap's axis.
template <typename AlphaAt>
int mixedAlpha(const ImageTap& tap, const AlphaAt& alphaAt)
{
    auto alpha = alphaAt(tap.sample);

    if (tap.shift == 0)
        return alpha;

    return mixByte(alpha, alphaAt(tap.neighbour), tap.shift);
}

// Samples an image again over the pixels of a box, for the alpha it casts.
class TransformedCasterSampler : public TransformedImageSampler
{
public:
    TransformedCasterSampler(const ImageView& imageToUse,
                             const Rect& rect,
                             const Transform& toBox,
                             Interpolation quality,
                             const PixelBox& wholeBox)
        : TransformedImageSampler(
              imageToUse, rect, toBox, quality, wholeBox, leastCastingReach)
    {
        auto isLevel = across.rowStep == 0 && down.stepping.columnStep == 0;
        isTurned = across.stepping.columnStep == 0 && down.rowStep == 0;
        auto isStraight = isLevel || isTurned;
        isCut = !isStraight || hasCutPixels();
        auto isNearestAlong = [&](const Axis& axis)
        {
            return isCut || quality == Interpolation::none
                       ? axis.isNearest()
                       : isNearestAcrossBoth(largestStep(across), largestStep(down));
        };
        auto setShares = [&](Axis& axis)
        {
            auto isNearest = isNearestAlong(axis);
            axis.takeEveryShare();

            if (isNearest)
                axis.takeNearest();
            else if (isCut && isStraight && stepsByWholeSamples(axis))
                axis.leaveOutSmallestShare();
        };
        setShares(across);
        setShares(down);

        lastSample = isCut ? LastSample::itsRed
                     : isLevel && isUnscaledAtWholePixels()
                         ? LastSample::itsAlpha
                         : LastSample::alphaBefore;
    }

    // For a row set and one of its columns.
    int castAlphaAt(int x) const
    {
        return isCut ? cutAlphaAt(x) * cutCoverageAt(x) / 255 : uncutAlphaAt(x);
    }

private:
    static bool stepsByWholeSamples(const Axis& axis)
    {
        constexpr auto one = (std::int64_t) oneSample;
        return axis.stepping.columnStep % one == 0 && axis.rowStep % one == 0;
    }

    static double largestStep(const Axis& axis)
    {
        return std::max(std::abs(axis.perColumn), std::abs(axis.perRow));
    }

    // Of an image whose sides run along the pixels.
    bool hasCutPixels() const
    {
        auto isCutWithin = [](double side, int low, int high)
        {
            return distanceFromWhole(side) > leastCut
                   && cutsPixelWithin(side, low, high);
        };
        auto isCutAt = [&](Point corner)
        {
            return isCutWithin(corner.x, box.left, box.right)
                   || isCutWithin(corner.y, box.top, box.bottom);
        };
        return isCutAt(corners[0]) || isCutAt(corners[2]);
    }

    // Columns from the left; rows either way.
    bool isUnscaledAtWholePixels() const
    {
        auto isAtWholePixel = [](Point corner)
        {
            return distanceFromWhole(corner.x) < roundingError
                   && distanceFromWhole(corner.y) < roundingError;
        };
        return across.perColumn == 1.0 && std::abs(down.perRow) == 1.0
               && isAtWholePixel(corners[0]) && isAtWholePixel(corners[2]);
    }

    int alphaOf(int column, int row) const
    {
        if (column != across.stepping.samples - 1 || row != down.stepping.samples - 1
            || lastSample == LastSample::itsAlpha)
            return sampleAt(column, row).a;

        if (lastSample == LastSample::itsRed)
            return sampleAt(column, row).r;

        if (column > 0)
            return sampleAt(column - 1, row).a;

        return row > 0 ? paddingAlpha : sampleAt(column, row).a;
    }

    int cutAlphaAt(int x) const
    {
        auto column = columnTapAt(x);
        auto row = rowTapAt(x);
        auto mixesNoOtherRow = row.shift == 0 || row.neighbour == row.sample;
        auto mixedRows = [&](int sample) -> int
        {
            if (mixesNoOtherRow && sample != column.sample)
                return sampleAt(sample, row.sample).a;

            auto inRow = [&](int rowSample) { return alphaOf(sample, rowSample); };
            return mixedAlpha(row, inRow);
        };
        return mixedAlpha(column, mixedRows);
    }

    int cutCoverageAt(int x) const
    {
        if (isFull(x))
            return 255;

        auto columnShare = (int) std::floor(across.exactShareAt(x) * wholeShare);
        auto rowShare = (int) std::floor(down.exactShareAt(x) * wholeShare);
        return columnShare * std::min(rowShare, wholeShare - 1) >> 22;
    }

    // Its own sample alone where an end of the image comes before the pixel's.
    ImageTap uncutTapAt(const Axis& axis, int x) const
    {
        const auto& stepping = axis.stepping;
        auto position = stepping.positionAt(x - box.left);
        auto half = (std::int64_t) std::min(
            0.5 * axis.samplesAcrossPixel * oneSample, largestPosition);
        auto end = (std::int64_t) stepping.samples << 32;
        auto tap = stepping.tapAt(x - box.left);

        if (position < half || position > end - half)
            tap.shift = 0;

        return tap;
    }

    int uncutAlphaAt(int x) const
    {
        auto column = uncutTapAt(across, x);
        auto row = uncutTapAt(down, x);
        auto mixedColumns = [&](int rowSample)
        {
            auto inColumn = [&](int sample) { return alphaOf(sample, rowSample); };
            return mixedAlpha(column, inColumn);
        };
        auto mixedRows = [&](int sample)
        {
            auto inRow = [&](int rowSample) { return alphaOf(sample, rowSample); };
            return mixedAlpha(row, inRow);
        };
        return isTurned ? mixedAlpha(row, mixedColumns)
                        : mixedAlpha(column, mixedRows);
    }

    bool isTurned = false;
    bool isCut = false;
    LastSample lastSample = LastSample::itsAlpha;
};

// From a space y up to pixels y down, from a corner `left` and `top` up from its origin.
Transform toPixelsFrom(double left, double top)
{
    return {1.0, 0.0, 0.0, -1.0, -left, top};
}
} // namespace

ImageCaster::ImageCaster(const ImageView& imageToUse,
                         const Rect& rectToUse,
                         int canvasHeight,
                         const PixelBox& area,
                         const PixelBox& areaToKeep)
    : image(imageToUse)
    , rect(rectToUse)
    , top(canvasHeight - rect.y - rect.height)
{
    auto fromTop = Rect {rect.x, top, rect.width, rect.height};
    auto columns = columnsOf(image.width, image.height, fromTop)
                       .pixelsWithin(area.left, area.right);
    auto down = rowsOf(image.width, image.height, fromTop);
    auto rows = down.pixelsWithin(area.top, area.bottom);
    auto rowsToKeep = down.pixelsWithin(areaToKeep.top, areaToKeep.bottom);
    auto right = rect.x + rect.width;
    auto bottom = top + rect.height;
    isAtWholePixels = isWholeNumber(rect.x) && isWholeNumber(top)
                      && isWholeNumber(rect.width) && isWholeNumber(rect.height);

    if (isAtWholePixels)
    {
        auto endWithin = [](double end, const std::array<int, 2>& pixels)
        { return (int) std::clamp(end, (double) pixels[0], (double) pixels[1]); };
        columns[1] = endWithin(right, columns);
        rows[1] = endWithin(bottom, rows);
        rowsToKeep[1] = endWithin(bottom, rowsToKeep);
    }

    box = intersectBoxes({columns[0], rows[0], columns[1], rows[1]}, area);
    pixelRowsToKeep = {rowsToKeep[0] - box.top, rowsToKeep[1] - box.top};
    boxBottom = canvasHeight - box.bottom;
    isCut = cutsPixelWithin(rect.x, box.left, box.right)
            || cutsPixelWithin(right, box.left, box.right)
            || cutsPixelWithin(top, box.top, box.bottom)
            || cutsPixelWithin(bottom, box.top, box.bottom);
}

Rect ImageCaster::getRectWithinBox() const
{
    auto fromBottom = rect.y - boxBottom;
    return {rect.x - box.left,
            (double) (box.bottom - box.top) - fromBottom - rect.height,
            rect.width,
            rect.height};
}

ImageCaster::Axes ImageCaster::axesOf(int width, int height) const
{
    auto within = getRectWithinBox();
    auto axes =
        Axes {columnsOf(width, height, within), rowsOf(width, height, within)};
    axes.down.setBottom(rect.y);
    return axes;
}

Mask ImageCaster::getAlpha(Interpolation quality) const
{
    auto alpha = Mask {box.right - box.left, box.bottom - box.top};
    auto rows = ImageRows {image, rect.width, rect.height, quality};
    auto axes = axesOf(rows.getWidth(), rows.getHeight());

    if (!rows.isReduced())
        axes.down.cropToPixels(pixelRowsToKeep);

    const auto& across = axes.across;
    const auto& down = axes.down;
    auto isPlain = isAtWholePixels && across.isUnscaled() && down.isUnscaled();
    auto takesNearest = [&](const ImageAxis& axis)
    {
        if (quality == Interpolation::none)
            return true;

        return isCut ? axis.getSamplesPerPixel() >= leastNearestReduction
                     : isNearestAcrossBoth(across.getSamplesPerPixel(),
                                           down.getSamplesPerPixel());
    };

    auto columnTaps = isPlain
                          ? unscaledTapsFrom(box.left - (int) rect.x, alpha.width)
                          : casterTapsOf(across,
                                         rows.getWidth(),
                                         alpha.width,
                                         {isCut, takesNearest(across)});
    auto rowTaps =
        isPlain
            ? unscaledTapsFrom(box.top - (int) top, alpha.height)
            : casterTapsOf(
                  down, rows.getHeight(), alpha.height, {isCut, takesNearest(down)});
    auto lastSample = isPlain ? LastSample::itsAlpha
                      : isCut ? LastSample::itsRed
                              : LastSample::alphaBefore;
    auto lastRow = down.getKept().end - 1;
    auto samples = CasterSamples {rows, columnTaps, rowTaps, lastRow, lastSample};
    auto columnShares = columnSharesOf(across, alpha.width);
    auto rowShares = rowSharesOf(
        down, rows.getHeight(), getRectWithinBox().y, rect.height, alpha.height);

    for (auto row = 0; row < alpha.height; ++row)
    {
        samples.setRow(rowTaps[row]);

        for (auto x = 0; x < alpha.width; ++x)
        {
            auto cast = samples.at(columnTaps[x], isCut);
            auto covered = isCut ? columnShares[x] * rowShares[row] >> 22 : 255;
            alpha.at(x, row) = (std::uint8_t) (cast * covered / 255);
        }
    }

    return alpha;
}

TransformedImageCaster::TransformedImageCaster(const ImageView& imageToUse,
                                               const Rect& rectToUse,
                                               const Transform& transform,
                                               int canvasHeight,
                                               const PixelBox& area)
    : image(imageToUse)
    , rect(rectToUse)
    , box(TransformedImageSampler::pixelBoxOf(
          rect,
          toPixelsFrom(0.0, canvasHeight).after(transform),
          area,
          leastCastingReach))
    , toBox(toPixelsFrom(box.left, canvasHeight - box.top).after(transform))
{
}

Mask TransformedImageCaster::getAlpha(Interpolation quality) const
{
    auto alpha = Mask {box.right - box.left, box.bottom - box.top};
    auto sampler = TransformedCasterSampler {
        image, rect, toBox, quality, {0, 0, alpha.width, alpha.height}};
    const auto& touched = sampler.getPixelBox();

    for (auto row = touched.top; row < touched.bottom; ++row)
    {
        sampler.setRow(row);
        auto [left, right] = sampler.getColumns();

        for (auto x = left; x < right; ++x)
            alpha.at(x, row) = (std::uint8_t) sampler.castAlphaAt(x);
    }

    return alpha;
}
} // namespace eacp::Canvas
