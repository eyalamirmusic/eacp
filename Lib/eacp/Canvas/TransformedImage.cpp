#include "TransformedImage.h"

namespace eacp::Canvas
{
namespace
{
constexpr auto partialShareBias = 1.0 / 32768.0;

// Half a pixel, less what doubles round away.
constexpr auto leastFullReach = 0.5 - 1.0e-10;

std::int64_t toStep(double samples)
{
    auto step = samples * oneSample;
    return (std::int64_t) std::clamp(step, -largestPosition, largestPosition);
}

// Wraps instead of overflowing.
std::int64_t stepped(std::int64_t first, std::int64_t step, int count)
{
    return (std::int64_t) ((std::uint64_t) first
                           + (std::uint64_t) step * (std::uint64_t) count);
}

bool isWithinPositions(double samples)
{
    return std::abs(samples) < largestPosition / oneSample;
}

int floorWithin(double position, int low, int high)
{
    return (int) std::clamp(std::floor(position), (double) low, (double) high);
}

int ceilWithin(double position, int low, int high)
{
    return (int) std::clamp(std::ceil(position), (double) low, (double) high);
}

// Too small for a position's fraction, as the cosine of a quarter turn is.
bool isNoStep(double step)
{
    return toStep(step) == 0;
}

// Rounded away when added to 1.
bool isLostInOne(double side)
{
    return std::abs(side) < 0x1p-53;
}

bool isUnit(double side)
{
    return std::abs(side) == 1.0;
}

// Reduced fourfold or more by every step that moves along the axis.
bool isFarReduced(double perColumn, double perRow)
{
    auto isFar = [](double step)
    { return isNoStep(step) || std::abs(step) >= leastNearestReduction; };
    return isFar(perColumn) && isFar(perRow);
}
} // namespace

std::int64_t ImageStepping::positionAt(int columnInBox) const
{
    return stepped(rowStart, columnStep, columnInBox);
}

ImageTap ImageStepping::tapAt(int columnInBox) const
{
    auto position = positionAt(columnInBox);
    auto within = [&](std::int64_t sample)
    {
        return (int) std::clamp(
            sample, (std::int64_t) 0, (std::int64_t) samples - 1);
    };
    auto sample = within(position >> 32);
    auto neighbour = neighbourAt(position);

    if (neighbour.shift == 0 || neighbour.shift > largestShift)
        return {sample, sample, 0};

    return {sample, within((position >> 32) + neighbour.side), neighbour.shift};
}

TransformedImageGrid::Axis::Axis(int samples,
                                 double perColumnToUse,
                                 double perRowToUse,
                                 Point origin)
    : stepping({samples, smallestShift, toStep(perColumnToUse), 0})
    , perColumn(perColumnToUse)
    , perRow(perRowToUse)
    , offset(-product(origin.x, perColumn) - product(origin.y, perRow))
    , samplesAcrossPixel(std::abs(perColumn) + std::abs(perRow))
    , rowStep(toStep(perRow))
{
    if (isFarReduced(perColumn, perRow))
        takeNearest();
}

void TransformedImageGrid::Axis::leaveOutSmallestShare()
{
    stepping.largestShift = std::min(stepping.largestShift, smallestShift - 1);
}

double TransformedImageGrid::Axis::at(double x, double y) const
{
    return product(x, perColumn) + product(y, perRow) + offset;
}

void TransformedImageGrid::Axis::startAt(const PixelBox& box)
{
    first = toPosition(at(box.left + 0.5, box.top + 0.5));
}

void TransformedImageGrid::Axis::setRow(int row, const PixelBox& box)
{
    rowPosition = product(row + 0.5, perRow) + offset;
    stepping.rowStart = stepped(first, rowStep, row - box.top);
}

double TransformedImageGrid::Axis::exactShareAt(int x) const
{
    auto position = (x + 0.5) * perColumn + rowPosition;
    auto shareAfter = [&](double distance)
    { return std::clamp(0.5 + distance / samplesAcrossPixel, 0.0, 1.0); };
    return std::max(
        shareAfter(position) + shareAfter(stepping.samples - position) - 1.0, 0.0);
}

double TransformedImageGrid::Axis::shareAt(int x) const
{
    auto share = exactShareAt(x);
    return share < 1.0 ? share - partialShareBias : share;
}

bool TransformedImageGrid::Axis::isFullAt(int x) const
{
    auto position = (x + 0.5) * perColumn + rowPosition;
    auto half = leastFullReach * samplesAcrossPixel;
    return position >= half && stepping.samples - position >= half;
}

ImageEnd TransformedImageGrid::Axis::endAt(int x) const
{
    auto position = (x + 0.5) * perColumn + rowPosition;
    auto half = leastFullReach * samplesAcrossPixel;

    if (stepping.samples - position < half)
        return ImageEnd::last;

    return position < half ? ImageEnd::first : ImageEnd::none;
}

std::array<int, 2> TransformedImageGrid::Axis::samplesFor(const PixelBox& box) const
{
    auto low = at(box.left, box.top);
    auto high = low;
    auto sampleCount = stepping.samples;

    for (auto position: {low,
                         at(box.right, box.top),
                         at(box.left, box.bottom),
                         at(box.right, box.bottom)})
    {
        if (!isWithinPositions(position))
            return {0, sampleCount};

        low = std::min(low, position);
        high = std::max(high, position);
    }

    auto margin = 2.0 + samplesAcrossPixel;
    return {floorWithin(low - margin, 0, sampleCount - 1),
            ceilWithin(high + margin, 1, sampleCount)};
}

TransformedImageGrid::SampleMatrix::SampleMatrix(int width,
                                                 int height,
                                                 const Rect& rect,
                                                 const Transform& toBitmap)
{
    auto toFloat = [](double x, double y) -> Point
    { return {(float) x, (float) y}; };
    auto acrossImage =
        Point {product(toBitmap.a, rect.width), product(toBitmap.b, rect.width)};
    auto upImage =
        Point {product(toBitmap.c, rect.height), product(toBitmap.d, rect.height)};
    auto bottomLeft = toBitmap.apply({rect.x, rect.y});
    origin = toFloat(bottomLeft.x + upImage.x, bottomLeft.y + upImage.y);
    across = toFloat(acrossImage.x / width, acrossImage.y / width);
    down = toFloat(-upImage.x / height, -upImage.y / height);
}

bool TransformedImageGrid::SampleMatrix::isInvertible() const
{
    auto area = product(across.x, down.y) - product(down.x, across.y);
    auto isUsable = [](const Axis& axis)
    {
        return std::isfinite(axis.offset) && std::isfinite(axis.samplesAcrossPixel)
               && axis.samplesAcrossPixel > 0.0;
    };
    auto axes = inverted(1, 1);
    return isFinite(across) && isFinite(down) && isFinite(origin) && area != 0.0
           && isUsable(axes[0]) && isUsable(axes[1]);
}

std::array<TransformedImageGrid::Axis, 2>
    TransformedImageGrid::SampleMatrix::inverted(int width, int height) const
{
    auto inverseArea = 1.0 / (product(across.x, down.y) - product(down.x, across.y));
    auto columnAxis = Axis {
        width, product(down.y, inverseArea), -product(down.x, inverseArea), origin};
    auto rowAxis = Axis {height,
                         -product(across.y, inverseArea),
                         product(across.x, inverseArea),
                         origin};
    auto isLevel = isNoStep(columnAxis.perRow) && isNoStep(rowAxis.perColumn);
    auto isTurned = isNoStep(columnAxis.perColumn) && isNoStep(rowAxis.perRow);
    auto isExact = isLevel ? isLostInOne(across.y) && isLostInOne(down.x)
                           : isLostInOne(across.x) && isLostInOne(down.y);
    auto areColumnsUnit = isLevel ? isUnit(across.x) : isTurned && isUnit(across.y);
    auto areRowsUnit = isLevel ? isUnit(down.y) : isTurned && isUnit(down.x);

    if (areColumnsUnit && (isExact || areRowsUnit))
        columnAxis.leaveOutSmallestShare();

    if (areRowsUnit && (isExact || areColumnsUnit))
        rowAxis.leaveOutSmallestShare();

    return {columnAxis, rowAxis};
}

bool TransformedImageGrid::canSample(const ImageView& image,
                                     const Rect& rect,
                                     const Transform& toBitmap)
{
    return hasPixels(image) && rect.width > 0.0 && rect.height > 0.0
           && SampleMatrix {image.width, image.height, rect, toBitmap}
                  .isInvertible();
}

std::array<Point, 4> TransformedImageGrid::cornersOf(const Rect& rect,
                                                     const Transform& toBitmap)
{
    auto right = rect.x + rect.width;
    auto top = rect.y + rect.height;
    return {toBitmap.apply({rect.x, rect.y}),
            toBitmap.apply({right, rect.y}),
            toBitmap.apply({right, top}),
            toBitmap.apply({rect.x, top})};
}

PixelBox TransformedImageGrid::pixelBoxOf(const Rect& rect,
                                          const Transform& toBitmap,
                                          const PixelBox& area,
                                          double leastReach)
{
    auto corners = cornersOf(rect, toBitmap);
    auto low = corners[0];
    auto high = corners[0];

    for (const auto& corner: corners)
    {
        low = {std::min(low.x, corner.x), std::min(low.y, corner.y)};
        high = {std::max(high.x, corner.x), std::max(high.y, corner.y)};
    }

    return intersectBoxes({floorWithin(low.x + leastReach, area.left, area.right),
                           floorWithin(low.y + leastReach, area.top, area.bottom),
                           ceilWithin(high.x - leastReach, area.left, area.right),
                           ceilWithin(high.y - leastReach, area.top, area.bottom)},
                          area);
}

ImageRows TransformedImageGrid::rowsOf(const ImageView& image,
                                       const Rect& rect,
                                       const Transform& toBitmap,
                                       Interpolation quality)
{
    auto lengthOf = [](double x, double y) { return std::sqrt(x * x + y * y); };
    return {image,
            rect.width * lengthOf(toBitmap.a, toBitmap.b),
            rect.height * lengthOf(toBitmap.c, toBitmap.d),
            quality};
}

TransformedImageGrid::TransformedImageGrid(const ImageView& image,
                                           const Rect& rect,
                                           const Transform& toBitmap,
                                           Interpolation quality,
                                           const PixelBox& area,
                                           double leastReachToUse)
    : leastReach(leastReachToUse)
    , corners(cornersOf(rect, toBitmap))
    , box(pixelBoxOf(rect, toBitmap, area, leastReach))
    , samples(rowsOf(image, rect, toBitmap, quality))
{
    if (box == PixelBox {})
        return;

    auto width = samples.getWidth();
    auto height = samples.getHeight();
    auto axes = SampleMatrix {width, height, rect, toBitmap}.inverted(width, height);
    across = axes[0];
    down = axes[1];
    across.startAt(box);
    down.startAt(box);

    if (quality == Interpolation::none)
    {
        across.takeNearest();
        down.takeNearest();
    }

    auto columnRange = across.samplesFor(box);
    auto rowRange = down.samplesFor(box);
    sampleBox = {columnRange[0], rowRange[0], columnRange[1], rowRange[1]};
    samples.select(columnRange, rowRange);
}

std::array<int, 2> TransformedImageGrid::columnsTouchedIn(int row) const
{
    auto low = (double) box.right;
    auto high = (double) box.left;
    auto include = [&](double x)
    {
        low = std::min(low, x);
        high = std::max(high, x);
    };

    for (auto i = 0; i < 4; ++i)
    {
        auto upper = corners[i];
        auto lower = corners[(i + 1) % 4];

        if (upper.y > lower.y)
            std::swap(upper, lower);

        if (lower.y < row || upper.y > row + 1.0)
            continue;

        auto crossing = [&](double y)
        {
            return upper.x
                   + (lower.x - upper.x) * (y - upper.y) / (lower.y - upper.y);
        };
        include(upper.y < row ? crossing(row) : upper.x);
        include(lower.y > row + 1.0 ? crossing(row + 1.0) : lower.x);
    }

    return {floorWithin(low + leastReach, box.left, box.right),
            ceilWithin(high - leastReach, box.left, box.right)};
}

void TransformedImageGrid::setRow(int rowFromTop)
{
    across.setRow(rowFromTop, box);
    down.setRow(rowFromTop, box);
    columns = columnsTouchedIn(rowFromTop);
    fullColumns = columns;
    auto coversWholly = [&](int x)
    { return across.isFullAt(x) && down.isFullAt(x); };

    while (fullColumns[0] < fullColumns[1] && !coversWholly(fullColumns[0]))
        ++fullColumns[0];

    while (fullColumns[0] < fullColumns[1] && !coversWholly(fullColumns[1] - 1))
        --fullColumns[1];
}

bool TransformedImageGrid::isFull(int x) const
{
    return x >= fullColumns[0] && x < fullColumns[1];
}

int TransformedImageGrid::coverageAt(int x) const
{
    if (isFull(x))
        return 255;

    auto share = across.shareAt(x) * down.shareAt(x);
    return (int) std::clamp(share * 256.0, 0.0, 255.0);
}

ImageEnd TransformedImageGrid::columnEndAt(int x) const
{
    return isFull(x) ? ImageEnd::none : across.endAt(x);
}

ImageEnd TransformedImageGrid::rowEndAt(int x) const
{
    return isFull(x) ? ImageEnd::none : down.endAt(x);
}

ImageTap TransformedImageGrid::tapAt(const ImageStepping& stepping,
                                     ImageEnd end,
                                     int x) const
{
    if (end == ImageEnd::none)
        return stepping.tapAt(x - box.left);

    auto sample = end == ImageEnd::first ? 0 : stepping.samples - 1;
    return {sample, sample, 0};
}

ImageTap TransformedImageGrid::columnTapAt(int x) const
{
    return tapAt(across.stepping, columnEndAt(x), x);
}

ImageTap TransformedImageGrid::rowTapAt(int x) const
{
    return tapAt(down.stepping, rowEndAt(x), x);
}

TransformedImageSampler::TransformedImageSampler(const ImageView& imageToUse,
                                                 const Rect& rect,
                                                 const Transform& toBitmap,
                                                 Interpolation quality,
                                                 const PixelBox& area,
                                                 double leastReachToUse)
    : TransformedImageGrid(
          imageToUse, rect, toBitmap, quality, area, leastReachToUse)
    , image(imageToUse)
{
    if (getPixelBox() != PixelBox {} && getSamples().isReduced())
        reduce();
}

void TransformedImageSampler::reduce()
{
    const auto& read = getSampleBox();
    auto line = Vector<Rgba8> {};
    auto width = read.right - read.left;
    reducedSamples.resize(width * (read.bottom - read.top));

    for (auto row = read.top; row < read.bottom; ++row)
    {
        getSamples().read(row, line);
        std::copy(line.begin(),
                  line.end(),
                  reducedSamples.data() + (row - read.top) * width);
    }
}

Rgba8 TransformedImageSampler::sampleAt(int column, int row) const
{
    if (reducedSamples.empty())
        return premultipliedPixel(image, column, row);

    const auto& read = getSampleBox();
    return reducedSamples[(row - read.top) * (read.right - read.left) + column
                          - read.left];
}

Rgba8 TransformedImageSampler::at(int x) const
{
    auto column = columnTapAt(x);
    auto row = rowTapAt(x);

    auto mixedRows = [&](int sample)
    {
        auto pixel = sampleAt(sample, row.sample);

        if (row.shift == 0)
            return pixel;

        return mixSamples(pixel, sampleAt(sample, row.neighbour), row.shift);
    };

    auto pixel = mixedRows(column.sample);

    if (column.shift == 0)
        return pixel;

    return mixSamples(pixel, mixedRows(column.neighbour), column.shift);
}
} // namespace eacp::Canvas
