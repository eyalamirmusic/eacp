#include "Hairline.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace eacp::Canvas
{
namespace
{
constexpr auto majorAxisTieTolerance = 1e-9;
constexpr auto positionBits = hairlinePositionBits;
constexpr auto fractionMask = hairlineOne - 1;
constexpr auto farthestCentre = 1073741824.0;
constexpr auto farthestRow = std::int64_t {1} << 30;

// Set-up: floor(value * 2^bits + 1/2).
std::int64_t toFixed(double value, int bits)
{
    return (std::int64_t) std::floor(std::ldexp(value, bits) + 0.5);
}

std::uint16_t coverageValue(double area)
{
    return area > 0.0 ? (std::uint16_t) (std::ceil(256.0 * area) - 1.0) : 0;
}

std::optional<HairlineRectangle> rectangleOf(
    double left, double top, double right, double bottom, int maskW, int maskH)
{
    if (std::isnan(left) || std::isnan(top) || std::isnan(right)
        || std::isnan(bottom))
        return std::nullopt;

    left = std::clamp(left, -1.0, maskW + 1.0);
    right = std::clamp(right, -1.0, maskW + 1.0);
    top = std::clamp(top, -1.0, maskH + 1.0);
    bottom = std::clamp(bottom, -1.0, maskH + 1.0);

    auto firstColumn = std::floor(left);
    auto lastColumn = std::ceil(right) - 1.0;
    auto firstRow = std::floor(top);
    auto lastRow = std::ceil(bottom) - 1.0;

    auto rectangle = HairlineRectangle {};
    rectangle.firstColumn = (std::int32_t) firstColumn;
    rectangle.lastColumn = (std::int32_t) lastColumn;
    rectangle.firstRow = (std::int32_t) firstRow;
    rectangle.lastRow = (std::int32_t) lastRow;
    rectangle.left = (std::int32_t) std::max(0.0, firstColumn);
    rectangle.right = (std::int32_t) std::min(maskW - 1.0, lastColumn);
    rectangle.top = (std::int32_t) std::max(0.0, firstRow);
    rectangle.bottom = (std::int32_t) std::min(maskH - 1.0, lastRow);

    if (rectangle.left > rectangle.right || rectangle.top > rectangle.bottom)
        return std::nullopt;

    auto covered = [](double from, double to, double pixel)
    { return std::max(0.0, std::min(to, pixel + 1.0) - std::max(from, pixel)); };

    auto columns = std::array {covered(left, right, firstColumn),
                               covered(left, right, firstColumn + 1.0),
                               covered(left, right, lastColumn)};
    auto rows = std::array {covered(top, bottom, firstRow),
                            covered(top, bottom, firstRow + 1.0),
                            covered(top, bottom, lastRow)};

    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 3; ++column)
            rectangle.values[(std::size_t) row][(std::size_t) column] =
                coverageValue(columns[(std::size_t) column]
                              * rows[(std::size_t) row]);

    return rectangle;
}

std::optional<HairlineRectangle> axisRectangle(
    Point from, Point to, double width, double capExtension, int maskW, int maskH)
{
    auto half = width / 2.0;

    if (from.y == to.y)
        return rectangleOf(std::min(from.x, to.x) - capExtension,
                           from.y - half,
                           std::max(from.x, to.x) + capExtension,
                           from.y + half,
                           maskW,
                           maskH);

    return rectangleOf(from.x - half,
                       std::min(from.y, to.y) - capExtension,
                       from.x + half,
                       std::max(from.y, to.y) + capExtension,
                       maskW,
                       maskH);
}

HairlineEndColumn endColumnOf(const HairlineSegment& segment,
                              std::int32_t column,
                              double share,
                              double width)
{
    auto end = HairlineEndColumn {};

    if (column < segment.first || column >= segment.last)
        return end;

    auto centre = hairlineCentre(segment, column - segment.first);
    auto lowest = hairlineLowestRow(segment, centre.fraction);
    end.firstRow = centre.row + lowest;

    for (auto i = 0; i < (int) end.values.size(); ++i)
    {
        auto profile = hairlineProfile(segment, centre.fraction, lowest + i);
        end.values[(std::size_t) i] =
            (std::uint16_t) std::max(0.0, std::floor(profile * share * width));
    }

    return end;
}

std::optional<HairlineSegment>
    steppedSegment(Point from, Point to, double width, int maskW, int maskH)
{
    auto dx = to.x - from.x;
    auto dy = to.y - from.y;

    if (dx == 0.0 && dy == 0.0)
        return std::nullopt;

    auto tie = std::abs(std::abs(dy) - std::abs(dx))
               <= majorAxisTieTolerance * std::max(std::abs(dx), std::abs(dy));
    auto yMajor = tie || std::abs(dy) > std::abs(dx);

    auto major0 = yMajor ? from.y : from.x;
    auto minor0 = yMajor ? from.x : from.y;
    auto major1 = yMajor ? to.y : to.x;
    auto minor1 = yMajor ? to.x : to.y;

    if (major1 < major0)
    {
        std::swap(major0, major1);
        std::swap(minor0, minor1);
    }

    auto majorSize = yMajor ? maskH : maskW;
    auto slope = (minor1 - minor0) / (major1 - major0);
    auto startColumn = std::floor(major0);
    auto endColumn = std::ceil(major1) - 1.0;
    auto first = std::max(0.0, startColumn);
    auto last = std::min((double) majorSize, endColumn + 1.0);

    if (first >= last)
        return std::nullopt;

    auto shareOf = [&](double column)
    { return std::min(major1, column + 1.0) - std::max(major0, column); };

    auto centre = minor0 + (first + 0.5 - major0) * slope;

    // A segment that stays off the mask draws nothing, nor does one whose
    // centre lies 2^30 pixels or more away.
    auto minorSize = yMajor ? maskW : maskH;
    auto reach = std::abs(slope) * (last - first + 1.0) + 8.0;

    if (!(std::abs(centre) < farthestCentre) || !(centre + reach >= 0.0)
        || !(centre - reach <= minorSize))
        return std::nullopt;

    auto origin = std::floor(centre);
    auto step = toFixed(slope, 2 * positionBits);
    auto stepWhole = step >> positionBits;

    auto segment = HairlineSegment {};
    segment.yMajor = yMajor ? 1 : 0;
    segment.level = slope == 0.0 ? 1 : 0;
    segment.first = (std::int32_t) first;
    segment.last = (std::int32_t) last;
    segment.startColumn = (std::int32_t) std::max(-1.0, startColumn);
    segment.endColumn = (std::int32_t) std::min((double) majorSize, endColumn);
    segment.origin = (std::int32_t) origin;
    segment.centre = (std::int32_t) toFixed(centre - origin, positionBits);
    segment.stepWhole = (std::int32_t) stepWhole;
    segment.stepFraction = (std::int32_t) (step - (stepWhole << positionBits));
    segment.slope = (std::int32_t) toFixed(std::abs(slope), positionBits);
    segment.halfThickness =
        (std::int32_t) toFixed(std::sqrt(1.0 + slope * slope) / 2.0, positionBits);
    segment.start =
        endColumnOf(segment, segment.startColumn, shareOf(startColumn), width);
    segment.end = endColumnOf(segment, segment.endColumn, shareOf(endColumn), width);
    return segment;
}

// floor((run * run + slope) / (2 * slope)) for run < slope <= 2^24: the
// numerator built as two 32-bit words from 12-bit halves of run, then divided
// a few bits at a time so that every remainder shifted stays within 32 bits.
std::int32_t cornerArea(std::uint32_t run, std::uint32_t slope)
{
    auto high = run >> 12;
    auto low = run & 0xFFFu;
    auto top = high * high;
    auto middle = 2u * high * low;
    auto bottom = low * low + slope;

    auto lowWord = bottom + ((middle & 0xFFFFFu) << 12);
    auto carry = lowWord < bottom ? 1u : 0u;
    auto withTop = lowWord + ((top & 0xFFu) << 24);
    carry += withTop < lowWord ? 1u : 0u;
    lowWord = withTop;
    auto highWord = (middle >> 20) + (top >> 8) + carry;

    auto divisor = 2u * slope;
    auto quotient = highWord / divisor;
    auto rest = highWord % divisor;

    for (auto shift: {28, 21, 14, 7, 0})
    {
        auto bits = shift == 28 ? 4 : 7;
        auto next = (rest << bits) | ((lowWord >> shift) & ((1u << bits) - 1u));
        quotient = (quotient << bits) + next / divisor;
        rest = next % divisor;
    }

    return (std::int32_t) quotient;
}

// The area, in fixed point, of a unit-wide column x in [-1/2, 1/2] between
// y = 0 and y = 1 and below the line y = offset + slope * x, for a slope in
// (0, 1].
std::int32_t areaBelow(std::int32_t offset, std::int32_t slope)
{
    auto low = offset - (slope >> 1);
    auto high = low + slope;

    if (high <= 0)
        return 0;

    if (low >= hairlineOne)
        return hairlineOne;

    if (low >= 0 && high <= hairlineOne)
        return offset;

    if (low < 0)
        return cornerArea((std::uint32_t) high, (std::uint32_t) slope);

    return hairlineOne
           - cornerArea((std::uint32_t) (hairlineOne - low), (std::uint32_t) slope);
}

// Whole columns' values on a mask: each pixel holds the largest until
// addOverlaps adds a quarter of the others, which are summed in tiles that
// exist only where values meet.
class WholeColumns
{
public:
    explicit WholeColumns(Mask& maskToUse)
        : width(maskToUse.width)
        , height(maskToUse.height)
        , pixels(maskToUse.pixels.data())
    {
    }

    void addWhole(std::int32_t x, std::int32_t y, std::int32_t value)
    {
        auto row = height - 1 - y;
        auto& largest = pixels[row * width + x];
        auto counted = std::min(255, value);

        if (largest != 0 && counted != 0)
            addOther(x, row, std::min((int) largest, counted));

        largest = (std::uint8_t) std::max((int) largest, counted);
    }

    void addOverlaps()
    {
        for (auto i = 0; i < tileStarts.size(); ++i)
            if (tileStarts[i] != noTile)
                addTile(i % tilesAcross * tileSize,
                        i / tilesAcross * tileSize,
                        others.data() + tileStarts[i]);
    }

    int width;
    int height;

private:
    static constexpr auto tileSize = 16;
    static constexpr auto noTile = -1;
    static constexpr auto saturatedOthers = 4 * 255;

    void addOther(int x, int row, int value)
    {
        if (tileStarts.empty())
        {
            tilesAcross = (width + tileSize - 1) / tileSize;
            auto tilesDown = (height + tileSize - 1) / tileSize;
            tileStarts.resize(tilesAcross * tilesDown, noTile);
        }

        auto& start = tileStarts[row / tileSize * tilesAcross + x / tileSize];

        if (start == noTile)
        {
            start = others.size();
            others.resize(start + tileSize * tileSize, 0);
        }

        auto& sum = others[start + row % tileSize * tileSize + x % tileSize];
        sum = (std::uint16_t) std::min(saturatedOthers, sum + value);
    }

    void addTile(int left, int top, const std::uint16_t* sums)
    {
        auto columns = std::min(tileSize, width - left);
        auto rows = std::min(tileSize, height - top);

        for (auto row = 0; row < rows; ++row)
        {
            auto* target = pixels + (top + row) * width + left;
            const auto* source = sums + row * tileSize;

            for (auto x = 0; x < columns; ++x)
                target[x] =
                    (std::uint8_t) std::min(255, target[x] + (source[x] >> 2));
        }
    }

    std::uint8_t* pixels;
    int tilesAcross = 0;
    Vector<int> tileStarts;
    Vector<std::uint16_t> others;
};

std::size_t pixelClass(std::int32_t pixel, std::int32_t first, std::int32_t last)
{
    if (pixel == first)
        return 0;

    return pixel == last ? 2 : 1;
}

void addRectangle(WholeColumns& out, const HairlineRectangle& rectangle)
{
    for (auto y = rectangle.top; y <= rectangle.bottom; ++y)
    {
        const auto& values =
            rectangle.values[pixelClass(y, rectangle.firstRow, rectangle.lastRow)];

        for (auto x = rectangle.left; x <= rectangle.right; ++x)
            out.addWhole(
                x,
                y,
                values[pixelClass(x, rectangle.firstColumn, rectangle.lastColumn)]);
    }
}

void addWholeColumns(WholeColumns& out,
                     const HairlineSegment& segment,
                     const std::array<std::uint16_t, 257>& widthTable)
{
    auto isEndColumn = [&](std::int32_t column)
    { return column == segment.startColumn || column == segment.endColumn; };

    auto first = segment.first;
    auto last = segment.last;

    if (first < last && isEndColumn(first))
        ++first;

    if (first < last && isEndColumn(last - 1))
        --last;

    auto yMajor = segment.yMajor != 0;
    auto minorSize = yMajor ? out.width : out.height;
    auto below = segment.halfThickness + (segment.slope >> 1);
    auto above = segment.halfThickness + segment.slope - (segment.slope >> 1);

    for (auto column = first; column < last; ++column)
    {
        auto centre = hairlineCentre(segment, column - segment.first);
        auto lowest = (centre.fraction - below) >> positionBits;
        auto highest =
            ((centre.fraction + above + fractionMask) >> positionBits) - 1;
        lowest = std::max(lowest, -centre.row);
        highest = std::min(highest, minorSize - 1 - centre.row);

        for (auto row = lowest; row <= highest; ++row)
        {
            auto profile = hairlineProfile(segment, centre.fraction, row);
            auto value = widthTable[(std::size_t) profile];
            auto minor = centre.row + row;

            if (yMajor)
                out.addWhole(minor, column, value);
            else
                out.addWhole(column, minor, value);
        }
    }
}

void addEndColumn(Mask& mask,
                  const HairlineSegment& segment,
                  std::int32_t column,
                  const HairlineEndColumn& end)
{
    if (column < segment.first || column >= segment.last)
        return;

    auto yMajor = segment.yMajor != 0;
    auto minorSize = yMajor ? mask.width : mask.height;
    auto* pixels = mask.pixels.data();

    for (auto i = 0; i < (int) end.values.size(); ++i)
    {
        auto minor = end.firstRow + i;

        if (minor < 0 || minor >= minorSize)
            continue;

        auto x = yMajor ? minor : column;
        auto y = yMajor ? column : minor;
        auto& pixel = pixels[(mask.height - 1 - y) * mask.width + x];
        pixel = (std::uint8_t) std::min(255, pixel + end.values[(std::size_t) i]);
    }
}

void addEndColumns(Mask& mask, const HairlineSegment& segment)
{
    addEndColumn(mask, segment, segment.startColumn, segment.start);

    if (segment.endColumn != segment.startColumn)
        addEndColumn(mask, segment, segment.endColumn, segment.end);
}
} // namespace

HairlineCentre hairlineCentre(const HairlineSegment& segment, std::int32_t k)
{
    // centre + k * stepWhole + floor(k * stepFraction / 2^24), in 64 bits for
    // any k: HairlineKernel keeps 32 bits up to ComputeCanvas::largestWidth.
    // The row is clamped to +-2^30, off any bitmap a column of it reaches.
    auto k64 = (std::int64_t) k;
    auto position = (std::int64_t) segment.centre + k64 * segment.stepWhole
                    + ((k64 * segment.stepFraction) >> positionBits);
    auto row = (std::int64_t) segment.origin + (position >> positionBits);

    auto centre = HairlineCentre {};
    centre.row = (std::int32_t) std::clamp(row, -farthestRow, farthestRow);
    centre.fraction = (std::int32_t) (position & fractionMask);
    return centre;
}

std::int32_t hairlineLowestRow(const HairlineSegment& segment, std::int32_t fraction)
{
    return (fraction - 2 * segment.halfThickness) >> positionBits;
}

std::int32_t hairlineHighestRow(const HairlineSegment& segment,
                                std::int32_t fraction)
{
    return (fraction + 2 * segment.halfThickness + fractionMask) >> positionBits;
}

std::int32_t hairlineProfile(const HairlineSegment& segment,
                             std::int32_t fraction,
                             std::int32_t row)
{
    auto rowStart = row * hairlineOne;

    if (segment.level != 0)
    {
        auto top = fraction + hairlineOne / 2;
        auto upperRow = ((top + fractionMask) >> positionBits) - 1;
        auto upperArea = top - upperRow * hairlineOne;
        auto upperValue =
            upperArea >= hairlineOne ? 256 : (upperArea >> (positionBits - 8)) + 1;

        if (row == upperRow)
            return upperValue;

        if (row == upperRow - 1)
            return 256 - upperValue;

        return 0;
    }

    auto upper = fraction + segment.halfThickness - rowStart;
    auto lower = fraction - segment.halfThickness - rowStart;

    if (segment.slope == 0)
        return (std::clamp(upper, 0, hairlineOne)
                - std::clamp(lower, 0, hairlineOne))
               >> (positionBits - 8);

    return (areaBelow(upper, segment.slope) - areaBelow(lower, segment.slope))
           >> (positionBits - 8);
}

HairlineStroke hairlineStroke(const Vector<Polyline>& lines,
                              double width,
                              double capExtension,
                              int maskWidth,
                              int maskHeight)
{
    auto stroke = HairlineStroke {};

    for (auto value = 0; value <= 256; ++value)
        stroke.widthTable[(std::size_t) value] =
            (std::uint16_t) std::floor(value * width);

    auto segmentCount = 0;

    for (const auto& line: lines)
        segmentCount += std::max(0, (int) line.size() - 1);

    for (const auto& line: lines)
    {
        for (auto i = 1; i < line.size(); ++i)
        {
            auto from = line[i - 1];
            auto to = line[i];
            auto axisAligned = from.x == to.x || from.y == to.y;

            if (segmentCount == 1 && axisAligned)
            {
                if (auto rectangle = axisRectangle(
                        from, to, width, capExtension, maskWidth, maskHeight))
                    stroke.rectangles.add(*rectangle);
            }
            else if (auto segment =
                         steppedSegment(from, to, width, maskWidth, maskHeight))
                stroke.segments.add(*segment);
        }
    }

    return stroke;
}

Mask hairlineCoverage(const HairlineStroke& stroke, int maskWidth, int maskHeight)
{
    auto mask = Mask {maskWidth, maskHeight};
    auto wholeColumns = WholeColumns {mask};

    for (const auto& rectangle: stroke.rectangles)
        addRectangle(wholeColumns, rectangle);

    for (const auto& segment: stroke.segments)
        addWholeColumns(wholeColumns, segment, stroke.widthTable);

    wholeColumns.addOverlaps();

    for (const auto& segment: stroke.segments)
        addEndColumns(mask, segment);

    return mask;
}
} // namespace eacp::Canvas
