#include "Hairline.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace eacp::Canvas
{
namespace
{
constexpr auto majorAxisTieTolerance = 1e-9;

struct PixelSum
{
    int wholeMax = 0;
    int wholeSum = 0;
    int endSum = 0;
};

// The integral of clamp(u, 0, 1) from 0 to u.
double rampIntegral(double u)
{
    if (u <= 0.0)
        return 0.0;

    if (u <= 1.0)
        return u * u / 2.0;

    return u - 0.5;
}

// The area of a unit-wide column x in [-1/2, 1/2] between y = 0 and y = 1 and
// below the line y = offset + slope * x.
double areaBelow(double offset, double slope)
{
    if (slope == 0.0)
        return std::clamp(offset, 0.0, 1.0);

    return (rampIntegral(offset + slope / 2.0) - rampIntegral(offset - slope / 2.0))
           / slope;
}

int slopedProfile(double centre, double slope, double thickness, int row)
{
    auto upper = centre + thickness / 2.0 - row;
    auto lower = centre - thickness / 2.0 - row;
    return (int) std::floor(256.0
                            * (areaBelow(upper, slope) - areaBelow(lower, slope)));
}

// A level segment's column: the row holding its upper edge takes
// floor(256 * area) + 1, the row below the rest of 256.
int levelProfile(double centre, int row)
{
    auto top = centre + 0.5;
    auto upperRow = (int) std::ceil(top) - 1;
    auto upperArea = top - upperRow;
    auto upperValue =
        upperArea >= 1.0 ? 256 : (int) std::floor(256.0 * upperArea) + 1;

    if (row == upperRow)
        return upperValue;

    if (row == upperRow - 1)
        return 256 - upperValue;

    return 0;
}

class Accumulator
{
public:
    Accumulator(int widthToUse, int heightToUse)
        : width(widthToUse)
        , height(heightToUse)
        , sums((std::size_t) (widthToUse * heightToUse))
    {
    }

    void add(int x, int y, int value, bool wholeColumn)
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
                    sum.wholeMax + (sum.wholeSum - sum.wholeMax) / 4.0 + sum.endSum;
                mask.at(x, height - 1 - y) =
                    (std::uint8_t) std::min(255.0, std::floor(value));
            }
        }

        return mask;
    }

    int width;
    int height;

private:
    std::vector<PixelSum> sums;
};

void addRectangle(
    Accumulator& out, double left, double top, double right, double bottom)
{
    auto x0 = std::max(0, (int) std::floor(left));
    auto x1 = std::min(out.width, (int) std::ceil(right));
    auto y0 = std::max(0, (int) std::floor(top));
    auto y1 = std::min(out.height, (int) std::ceil(bottom));

    for (auto y = y0; y < y1; ++y)
    {
        auto coveredY = std::min(bottom, y + 1.0) - std::max(top, (double) y);

        for (auto x = x0; x < x1; ++x)
        {
            auto coveredX = std::min(right, x + 1.0) - std::max(left, (double) x);
            auto area = std::max(0.0, coveredX) * std::max(0.0, coveredY);
            out.add(x, y, (int) std::ceil(256.0 * area) - 1, true);
        }
    }
}

void addAxisSegment(
    Accumulator& out, Point from, Point to, double width, double capExtension)
{
    auto half = width / 2.0;

    if (from.y == to.y)
        addRectangle(out,
                     std::min(from.x, to.x) - capExtension,
                     from.y - half,
                     std::max(from.x, to.x) + capExtension,
                     from.y + half);
    else
        addRectangle(out,
                     from.x - half,
                     std::min(from.y, to.y) - capExtension,
                     from.x + half,
                     std::max(from.y, to.y) + capExtension);
}

void addSteppedSegment(Accumulator& out, Point from, Point to, double width)
{
    auto dx = to.x - from.x;
    auto dy = to.y - from.y;

    if (dx == 0.0 && dy == 0.0)
        return;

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

    auto majorSize = yMajor ? out.height : out.width;
    auto minorSize = yMajor ? out.width : out.height;
    auto slope = (minor1 - minor0) / (major1 - major0);
    auto thickness = std::hypot(1.0, slope);
    auto first = std::max(0, (int) std::floor(major0));
    auto last = std::min(majorSize, (int) std::ceil(major1));

    for (auto column = first; column < last; ++column)
    {
        auto share =
            std::min(major1, column + 1.0) - std::max(major0, (double) column);

        if (share <= 0.0)
            continue;

        auto wholeColumn =
            column > std::floor(major0) && column < std::ceil(major1) - 1;
        auto centre = minor0 + (column + 0.5 - major0) * slope;
        auto lowest = std::max(0, (int) std::floor(centre - thickness));
        auto highest = std::min(minorSize - 1, (int) std::ceil(centre + thickness));

        for (auto row = lowest; row <= highest; ++row)
        {
            auto profile = slope == 0.0
                               ? levelProfile(centre, row)
                               : slopedProfile(centre, slope, thickness, row);
            auto value = (int) std::floor(profile * share * width);

            if (yMajor)
                out.add(row, column, value, wholeColumn);
            else
                out.add(column, row, value, wholeColumn);
        }
    }
}
} // namespace

Mask hairlineCoverage(const Vector<Polyline>& lines,
                      double width,
                      double capExtension,
                      int maskWidth,
                      int maskHeight)
{
    auto out = Accumulator {maskWidth, maskHeight};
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
                addAxisSegment(out, from, to, width, capExtension);
            else
                addSteppedSegment(out, from, to, width);
        }
    }

    return out.finish();
}
} // namespace eacp::Canvas
