#include "Hairline.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace eacp::Canvas
{
namespace
{
constexpr auto majorAxisTieTolerance = 1e-9;
constexpr auto positionBits = hairlinePositionBits;
constexpr auto halfBits = positionBits / 2;
constexpr auto halfMask = (1 << halfBits) - 1;
constexpr auto fractionMask = hairlineOne - 1;
constexpr auto farthestCentre = 1073741824.0;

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

struct PixelSum
{
    std::int32_t wholeMax = 0;
    std::int32_t wholeSum = 0;
    std::int32_t endSum = 0;
};

class Accumulator
{
public:
    Accumulator(int widthToUse, int heightToUse)
        : width(widthToUse)
        , height(heightToUse)
        , sums((std::size_t) (widthToUse * heightToUse))
    {
    }

    void add(std::int32_t x, std::int32_t y, std::int32_t value, bool wholeColumn)
    {
        if (value <= 0 || x < 0 || y < 0 || x >= width || y >= height)
            return;

        auto& sum = sums[(std::size_t) (y * width + x)];

        if (!wholeColumn)
        {
            sum.endSum += value;
            return;
        }

        sum.wholeMax = std::max(sum.wholeMax, value);
        sum.wholeSum += value;
    }

    Mask finish() const
    {
        auto mask = Mask {width, height};

        for (auto y = 0; y < height; ++y)
        {
            for (auto x = 0; x < width; ++x)
            {
                const auto& sum = sums[(std::size_t) (y * width + x)];
                auto value =
                    sum.wholeMax + ((sum.wholeSum - sum.wholeMax) >> 2) + sum.endSum;
                mask.at(x, height - 1 - y) = (std::uint8_t) std::min(255, value);
            }
        }

        return mask;
    }

    int width;
    int height;

private:
    std::vector<PixelSum> sums;
};

std::size_t pixelClass(std::int32_t pixel, std::int32_t first, std::int32_t last)
{
    if (pixel == first)
        return 0;

    return pixel == last ? 2 : 1;
}

void addRectangle(Accumulator& out, const HairlineRectangle& rectangle)
{
    for (auto y = rectangle.top; y <= rectangle.bottom; ++y)
    {
        const auto& values =
            rectangle.values[pixelClass(y, rectangle.firstRow, rectangle.lastRow)];

        for (auto x = rectangle.left; x <= rectangle.right; ++x)
            out.add(
                x,
                y,
                values[pixelClass(x, rectangle.firstColumn, rectangle.lastColumn)],
                true);
    }
}

void addSegment(Accumulator& out,
                const HairlineSegment& segment,
                const std::array<std::uint16_t, 257>& widthTable)
{
    auto minorSize = segment.yMajor != 0 ? out.width : out.height;

    for (auto column = segment.first; column < segment.last; ++column)
    {
        auto centre = hairlineCentre(segment, column - segment.first);
        auto lowest = hairlineLowestRow(segment, centre.fraction);
        auto highest = hairlineHighestRow(segment, centre.fraction);
        auto isStart = column == segment.startColumn;
        auto isEnd = column == segment.endColumn;
        const auto& end = isStart ? segment.start : segment.end;

        for (auto row = lowest; row <= highest; ++row)
        {
            auto minor = centre.row + row;

            if (minor < 0 || minor >= minorSize)
                continue;

            auto value = 0;

            if (isStart || isEnd)
            {
                auto index = minor - end.firstRow;

                if (index >= 0 && index < (std::int32_t) end.values.size())
                    value = end.values[(std::size_t) index];
            }
            else
                value = widthTable[(std::size_t) hairlineProfile(
                    segment, centre.fraction, row)];

            if (segment.yMajor != 0)
                out.add(minor, column, value, !isStart && !isEnd);
            else
                out.add(column, minor, value, !isStart && !isEnd);
        }
    }
}
} // namespace

HairlineCentre hairlineCentre(const HairlineSegment& segment, std::int32_t k)
{
    // centre + k * stepWhole + floor(k * stepFraction / 2^24), split into a
    // whole row and a fraction without leaving 32 bits: each factor is taken
    // in 12-bit halves, k being below 2^15.
    auto fractionHigh = segment.stepFraction >> halfBits;
    auto fractionLow = segment.stepFraction & halfMask;
    auto fractionPart =
        (k * fractionHigh + ((k * fractionLow) >> halfBits)) >> halfBits;
    auto wholeHigh = segment.stepWhole >> halfBits;
    auto wholeLow = segment.stepWhole & halfMask;
    auto rest = segment.centre + k * wholeLow + fractionPart;
    auto scaled = k * wholeHigh + (rest >> halfBits);

    auto centre = HairlineCentre {};
    centre.row = segment.origin + (scaled >> halfBits);
    centre.fraction = ((scaled & halfMask) << halfBits) | (rest & halfMask);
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
    auto out = Accumulator {maskWidth, maskHeight};

    for (const auto& rectangle: stroke.rectangles)
        addRectangle(out, rectangle);

    for (const auto& segment: stroke.segments)
        addSegment(out, segment, stroke.widthTable);

    return out.finish();
}
} // namespace eacp::Canvas
