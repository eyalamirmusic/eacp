#pragma once

#include <eacp/Canvas/Hairline.h>

#include <algorithm>

// The definition of hairlineCoverage: three sums for every pixel of the mask,
// every row a column's band can reach looked at.
namespace CanvasTesting::ReferenceHairline
{
using namespace eacp;
using namespace eacp::Canvas;

struct PixelSum
{
    std::int32_t wholeMax = 0;
    std::int32_t wholeSum = 0;
    std::int32_t wholeCount = 0;
    std::int32_t endSum = 0;
};

// Pixels by what met in them, so that a test can tell it reached each case.
struct PixelCounts
{
    int covered = 0;
    int wholesMet = 0;
    int wholesMetEnds = 0;
    int clamped = 0;
};

class Accumulator
{
public:
    Accumulator(int widthToUse, int heightToUse, PixelCounts& countsToUse)
        : width(widthToUse)
        , height(heightToUse)
        , counts(countsToUse)
    {
        sums.resize(width * height);
    }

    void add(std::int32_t x, std::int32_t y, std::int32_t value, bool wholeColumn)
    {
        if (value <= 0 || x < 0 || y < 0 || x >= width || y >= height)
            return;

        auto& sum = sums[y * width + x];

        if (!wholeColumn)
        {
            sum.endSum += value;
            return;
        }

        sum.wholeMax = std::max(sum.wholeMax, value);
        sum.wholeSum += value;
        ++sum.wholeCount;
    }

    Mask finish()
    {
        auto mask = Mask {width, height};

        for (auto y = 0; y < height; ++y)
        {
            for (auto x = 0; x < width; ++x)
            {
                const auto& sum = sums[y * width + x];
                auto value =
                    sum.wholeMax + ((sum.wholeSum - sum.wholeMax) >> 2) + sum.endSum;
                mask.at(x, height - 1 - y) = (std::uint8_t) std::min(255, value);

                counts.covered += value > 0 ? 1 : 0;
                counts.wholesMet += sum.wholeCount > 1 ? 1 : 0;
                counts.wholesMetEnds += sum.wholeCount > 0 && sum.endSum > 0 ? 1 : 0;
                counts.clamped += value > 255 ? 1 : 0;
            }
        }

        return mask;
    }

    int width;
    int height;

private:
    PixelCounts& counts;
    Vector<PixelSum> sums;
};

inline std::size_t
    pixelClass(std::int32_t pixel, std::int32_t first, std::int32_t last)
{
    if (pixel == first)
        return 0;

    return pixel == last ? 2 : 1;
}

inline void addRectangle(Accumulator& out, const HairlineRectangle& rectangle)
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

inline void addSegment(Accumulator& out,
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

inline Mask hairlineCoverage(const HairlineStroke& stroke,
                             int maskWidth,
                             int maskHeight,
                             PixelCounts& counts)
{
    auto out = Accumulator {maskWidth, maskHeight, counts};

    for (const auto& rectangle: stroke.rectangles)
        addRectangle(out, rectangle);

    for (const auto& segment: stroke.segments)
        addSegment(out, segment, stroke.widthTable);

    return out.finish();
}
} // namespace CanvasTesting::ReferenceHairline
