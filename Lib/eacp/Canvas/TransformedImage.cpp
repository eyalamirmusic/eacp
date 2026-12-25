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

TransformedImageSampler::Axis::Axis(int samplesToUse,
                                    double perColumnToUse,
                                    double perRowToUse,
                                    Point origin)
    : samples(samplesToUse)
    , perColumn(perColumnToUse)
    , perRow(perRowToUse)
    , offset(-product(origin.x, perColumn) - product(origin.y, perRow))
    , samplesAcrossPixel(std::abs(perColumn) + std::abs(perRow))
    , isNearest(isFarReduced(perColumn, perRow))
    , columnStep(toStep(perColumn))
    , rowStep(toStep(perRow))
{
}

double TransformedImageSampler::Axis::at(double x, double y) const
{
    return product(x, perColumn) + product(y, perRow) + offset;
}

void TransformedImageSampler::Axis::startAt(const PixelBox& box)
{
    first = toPosition(at(box.left + 0.5, box.top + 0.5));
    firstColumn = box.left;
}

void TransformedImageSampler::Axis::setRow(int row, const PixelBox& box)
{
    rowPosition = product(row + 0.5, perRow) + offset;
    rowFirst = stepped(first, rowStep, row - box.top);
}

double TransformedImageSampler::Axis::exactShareAt(int x) const
{
    auto position = (x + 0.5) * perColumn + rowPosition;
    auto shareAfter = [&](double distance)
    { return std::clamp(0.5 + distance / samplesAcrossPixel, 0.0, 1.0); };
    return std::max(shareAfter(position) + shareAfter(samples - position) - 1.0,
                    0.0);
}

double TransformedImageSampler::Axis::shareAt(int x) const
{
    auto share = exactShareAt(x);
    return share < 1.0 ? share - partialShareBias : share;
}

bool TransformedImageSampler::Axis::isFullAt(int x) const
{
    auto position = (x + 0.5) * perColumn + rowPosition;
    auto half = leastFullReach * samplesAcrossPixel;
    return position >= half && samples - position >= half;
}

std::int64_t TransformedImageSampler::Axis::positionAt(int x) const
{
    return stepped(rowFirst, columnStep, x - firstColumn);
}

ImageTap TransformedImageSampler::Axis::tapAt(int x) const
{
    auto position = positionAt(x);
    auto within = [&](std::int64_t sample)
    {
        return (int) std::clamp(
            sample, (std::int64_t) 0, (std::int64_t) samples - 1);
    };
    auto sample = within(position >> 32);
    auto neighbour = neighbourAt(position);

    if (isNearest || neighbour.shift == 0
        || (isUnscaled && neighbour.shift == smallestShift))
        return {sample, sample, 0};

    return {sample, within((position >> 32) + neighbour.side), neighbour.shift};
}

ImageTap TransformedImageSampler::Axis::tapAtEdge(int x) const
{
    auto position = (x + 0.5) * perColumn + rowPosition;
    auto half = leastFullReach * samplesAcrossPixel;

    if (samples - position < half)
        return {samples - 1, samples - 1, 0};

    return position < half ? ImageTap {} : tapAt(x);
}

std::array<int, 2>
    TransformedImageSampler::Axis::samplesFor(const PixelBox& box) const
{
    auto low = at(box.left, box.top);
    auto high = low;

    for (auto position: {at(box.right, box.top),
                         at(box.left, box.bottom),
                         at(box.right, box.bottom)})
    {
        low = std::min(low, position);
        high = std::max(high, position);
    }

    auto margin = 2.0 + samplesAcrossPixel;
    return {floorWithin(low - margin, 0, samples - 1),
            ceilWithin(high + margin, 1, samples)};
}

TransformedImageSampler::SampleMatrix::SampleMatrix(int width,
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

bool TransformedImageSampler::SampleMatrix::isInvertible() const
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

std::array<TransformedImageSampler::Axis, 2>
    TransformedImageSampler::SampleMatrix::inverted(int width, int height) const
{
    auto inverseArea = 1.0 / (product(across.x, down.y) - product(down.x, across.y));
    auto columns = Axis {
        width, product(down.y, inverseArea), -product(down.x, inverseArea), origin};
    auto rows = Axis {height,
                      -product(across.y, inverseArea),
                      product(across.x, inverseArea),
                      origin};
    auto isLevel = isNoStep(columns.perRow) && isNoStep(rows.perColumn);
    auto isTurned = isNoStep(columns.perColumn) && isNoStep(rows.perRow);
    auto isExact = isLevel ? isLostInOne(across.y) && isLostInOne(down.x)
                           : isLostInOne(across.x) && isLostInOne(down.y);
    auto areColumnsUnit = isLevel ? isUnit(across.x) : isTurned && isUnit(across.y);
    auto areRowsUnit = isLevel ? isUnit(down.y) : isTurned && isUnit(down.x);
    columns.isUnscaled = areColumnsUnit && (isExact || areRowsUnit);
    rows.isUnscaled = areRowsUnit && (isExact || areColumnsUnit);
    return {columns, rows};
}

bool TransformedImageSampler::canSample(const ImageView& image,
                                        const Rect& rect,
                                        const Transform& toBitmap)
{
    return hasPixels(image) && rect.width > 0.0 && rect.height > 0.0
           && SampleMatrix {image.width, image.height, rect, toBitmap}
                  .isInvertible();
}

TransformedImageSampler::TransformedImageSampler(const ImageView& imageToUse,
                                                 const Rect& rect,
                                                 const Transform& toBitmap,
                                                 Interpolation quality,
                                                 const PixelBox& area,
                                                 double leastReachToUse)
    : image(imageToUse)
    , leastReach(leastReachToUse)
    , corners(cornersOf(rect, toBitmap))
    , box(pixelBoxOf(rect, toBitmap, area, leastReach))
{
    if (box == PixelBox {})
        return;

    auto lengthOf = [](double x, double y) { return std::sqrt(x * x + y * y); };
    auto rows = ImageRows {image,
                           rect.width * lengthOf(toBitmap.a, toBitmap.b),
                           rect.height * lengthOf(toBitmap.c, toBitmap.d),
                           quality};
    auto matrix = SampleMatrix {rows.getWidth(), rows.getHeight(), rect, toBitmap};
    auto axes = matrix.inverted(rows.getWidth(), rows.getHeight());
    across = axes[0];
    down = axes[1];
    across.startAt(box);
    down.startAt(box);

    if (quality == Interpolation::none)
    {
        across.isNearest = true;
        down.isNearest = true;
    }

    if (rows.isReduced())
        reduce(rows);
}

std::array<Point, 4> TransformedImageSampler::cornersOf(const Rect& rect,
                                                        const Transform& toBitmap)
{
    auto right = rect.x + rect.width;
    auto top = rect.y + rect.height;
    return {toBitmap.apply({rect.x, rect.y}),
            toBitmap.apply({right, rect.y}),
            toBitmap.apply({right, top}),
            toBitmap.apply({rect.x, top})};
}

PixelBox TransformedImageSampler::pixelBoxOf(const Rect& rect,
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

void TransformedImageSampler::reduce(ImageRows& reduced)
{
    auto columnRange = across.samplesFor(box);
    auto rowRange = down.samplesFor(box);
    auto line = Vector<Rgba8> {};
    firstColumn = columnRange[0];
    firstRow = rowRange[0];
    samplesPerRow = columnRange[1] - columnRange[0];
    reducedSamples.resize(samplesPerRow * (rowRange[1] - rowRange[0]));
    reduced.select(columnRange, rowRange);

    for (auto row = rowRange[0]; row < rowRange[1]; ++row)
    {
        reduced.read(row, line);
        std::copy(line.begin(),
                  line.end(),
                  reducedSamples.data() + (row - firstRow) * samplesPerRow);
    }
}

std::array<int, 2> TransformedImageSampler::columnsTouchedIn(int row) const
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

void TransformedImageSampler::setRow(int rowFromTop)
{
    across.setRow(rowFromTop, box);
    down.setRow(rowFromTop, box);
    columns = columnsTouchedIn(rowFromTop);
    fullColumns = columns;
    auto isFull = [&](int x) { return across.isFullAt(x) && down.isFullAt(x); };

    while (fullColumns[0] < fullColumns[1] && !isFull(fullColumns[0]))
        ++fullColumns[0];

    while (fullColumns[0] < fullColumns[1] && !isFull(fullColumns[1] - 1))
        --fullColumns[1];
}

Rgba8 TransformedImageSampler::sampleAt(int column, int row) const
{
    if (!reducedSamples.empty())
        return reducedSamples[(row - firstRow) * samplesPerRow + column
                              - firstColumn];

    return premultipliedPixel(image, column, row);
}

Rgba8 TransformedImageSampler::at(int x) const
{
    auto isFull = x >= fullColumns[0] && x < fullColumns[1];
    auto column = isFull ? across.tapAt(x) : across.tapAtEdge(x);
    auto row = isFull ? down.tapAt(x) : down.tapAtEdge(x);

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

int TransformedImageSampler::coverageAt(int x) const
{
    if (x >= fullColumns[0] && x < fullColumns[1])
        return 255;

    auto share = across.shareAt(x) * down.shareAt(x);
    return (int) std::clamp(share * 256.0, 0.0, 255.0);
}
} // namespace eacp::Canvas
