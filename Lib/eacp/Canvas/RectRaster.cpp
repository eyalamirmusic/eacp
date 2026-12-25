#include "RectRaster.h"
#include "FixedPoint.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace eacp::Canvas
{
using namespace FixedPoint;

namespace
{
constexpr auto eightBitShift = subpixelBits - 8;
constexpr auto full = 255;

using AxisCoverage = Vector<LineCoverage>;

AxisCoverage boxAxisCoverage(std::int64_t lo, std::int64_t hi, int count)
{
    auto axis = AxisCoverage {};
    axis.resize(count);

    for (auto p = 0; p < count; ++p)
    {
        auto start = p * subpixelScale;
        auto end = start + subpixelScale;

        if (hi <= start || lo >= end)
            continue;

        auto a = lo > start ? (int) ((lo - start) >> eightBitShift) : 0;
        auto b = full;
        auto widenedB = full;

        if (hi < end)
        {
            b = (int) ((hi - start + (1 << eightBitShift) - 1) >> eightBitShift) - 1;
            widenedB = (b == full - 1 && lo <= start) ? full : b;
        }

        axis[p] = {std::max(b - a, 0), std::max(widenedB - a, 0)};
    }

    return axis;
}

constexpr auto fillRectScale = 256;

std::int64_t quantizeFillRect(double v, int first, int count)
{
    auto limited = std::clamp(v, first - 1.0, (double) first + count + 1.0);
    return (std::int64_t) std::trunc(limited * fillRectScale + 0.5);
}

// The 8-bit coverage of a span's lower and upper side within each pixel, full
// where the side lies outside it; untouched pixels are outside the span.
struct SideCoverage
{
    int lower = full;
    int upper = full;
    bool touched = false;
};

Vector<SideCoverage> boxSides(std::int64_t lo, std::int64_t hi, int count)
{
    auto sides = Vector<SideCoverage> {};
    sides.resize(count);

    for (auto p = 0; p < count; ++p)
    {
        auto start = p * subpixelScale;
        auto end = start + subpixelScale;

        if (hi <= start || lo >= end)
            continue;

        auto& side = sides[p];
        side.touched = true;

        if (lo > start)
            side.lower = full - (int) ((lo - start) >> eightBitShift);

        if (hi < end)
            side.upper =
                (int) ((hi - start + (1 << eightBitShift) - 1) >> eightBitShift) - 1;
    }

    return sides;
}

Vector<SideCoverage> fillRectSides(double lo, double hi, int count)
{
    auto qLo = quantizeFillRect(lo, 0, count);
    auto qHi = quantizeFillRect(hi, 0, count);
    auto sides = Vector<SideCoverage> {};
    sides.resize(count);

    for (auto p = 0; p < count; ++p)
    {
        auto start = (std::int64_t) p * fillRectScale;
        auto end = start + fillRectScale;

        if (qHi <= start || qLo >= end)
            continue;

        auto& side = sides[p];
        side.touched = true;

        if (qLo > start)
            side.lower = full - (int) (qLo - start);

        if (qHi < end)
            side.upper = (int) (qHi - start) - 1;
    }

    return sides;
}

bool isUncut(const SideCoverage& side)
{
    return side.touched && side.lower == full && side.upper == full;
}

int clippedLength(const SideCoverage& shape, const SideCoverage& clip)
{
    if (!shape.touched || !clip.touched)
        return 0;

    return std::max(
        shape.lower * clip.lower / full + shape.upper * clip.upper / full - full, 0);
}

LineCoverage evenly(int coverage)
{
    return {coverage, coverage};
}

AxisCoverage clippedAxis(const Vector<SideCoverage>& shape,
                         const Vector<SideCoverage>& clip)
{
    auto axis = AxisCoverage {};

    for (auto p = 0; p < shape.size(); ++p)
        axis.add(evenly(clippedLength(shape[p], clip[p])));

    return axis;
}

AxisCoverage clippedBoxAxis(
    std::int64_t lo, std::int64_t hi, double clipLo, double clipHi, int count)
{
    auto axis = boxAxisCoverage(lo, hi, count);
    auto shape = boxSides(lo, hi, count);
    auto clip = fillRectSides(clipLo, clipHi, count);

    for (auto p = 0; p < count; ++p)
    {
        if (!isUncut(clip[p]))
            axis[p] = evenly(clippedLength(shape[p], clip[p]));
    }

    return axis;
}

RectCoverage coverageOf(AxisCoverage columns, AxisCoverage rowsFromBottom)
{
    std::reverse(rowsFromBottom.begin(), rowsFromBottom.end());
    return {std::move(columns), std::move(rowsFromBottom)};
}

Mask maskOf(const RectCoverage& coverage)
{
    auto width = coverage.columns.size();
    auto height = coverage.rows.size();
    auto mask = Mask {width, height};

    for (auto y = 0; y < height; ++y)
        for (auto x = 0; x < width; ++x)
            mask.at(x, y) = (std::uint8_t) crossedCoverage(coverage.columns[x],
                                                           coverage.rows[y]);

    return mask;
}

// Sides beyond 2^31 pixels are taken at 2^31, and a rect with a NaN side, such
// as an infinite origin and the opposite infinite size, is empty.
Rect normalized(const Rect& rect)
{
    constexpr auto limit = 2147483648.0;
    auto x1 = rect.x + rect.width;
    auto y1 = rect.y + rect.height;

    if (std::isnan(x1) || std::isnan(y1))
        return {};

    auto inRange = [&](double v) { return std::abs(v) <= limit; };

    if (!inRange(rect.x) || !inRange(x1) || !inRange(rect.y) || !inRange(y1))
    {
        auto x0 = std::clamp(rect.x, -limit, limit);
        auto y0 = std::clamp(rect.y, -limit, limit);
        x1 = std::clamp(x1, -limit, limit);
        y1 = std::clamp(y1, -limit, limit);
        return {std::min(x0, x1),
                std::min(y0, y1),
                std::abs(x1 - x0),
                std::abs(y1 - y0)};
    }

    auto left = std::min(rect.x, x1);
    auto bottom = std::min(rect.y, y1);
    return {left, bottom, std::abs(rect.width), std::abs(rect.height)};
}

AxisCoverage fillRectAxisCoverage(double lo, double hi, int first, int count)
{
    constexpr auto scale = fillRectScale;
    auto qLo = quantizeFillRect(lo, first, count);
    auto qHi = quantizeFillRect(hi, first, count);
    auto axis = AxisCoverage {};
    axis.resize(count);

    for (auto p = 0; p < count; ++p)
    {
        auto start = ((std::int64_t) first + p) * scale;
        auto covered = std::min(qHi, start + scale) - std::max(qLo, start);
        axis[p] = evenly((int) std::max(covered - 1, std::int64_t {0}));
    }

    return axis;
}

struct AxisRange
{
    int first = 0;
    int end = 0;
};

bool isWhole(double v)
{
    return (std::int64_t) std::floor(v * fillRectScale + 0.5) % fillRectScale == 0;
}

// The pixels an axis of a shape, or of a clip, touches.
AxisRange pixelsBetween(std::int64_t lo, std::int64_t hi, std::int64_t scale)
{
    return {(int) floorDiv(lo, scale), (int) floorDiv(hi - 1, scale) + 1};
}

// Whether a shape with a shadow gets the clip's last coverage in its last pixel.
bool takesClipsLastSide(const AxisRange& shape, const AxisRange& clip)
{
    return shape.first < clip.first && shape.end > clip.first
           && shape.end <= clip.end;
}

int lastSideOf(double clipLo, double clipHi, const AxisRange& clip, int count)
{
    return fillRectSides(clipLo, clipHi, count)[clip.end - 1].upper;
}

AxisRange columnsOf(const PixelBox& box)
{
    return {box.left, box.right};
}

AxisRange rowsFromBottom(const PixelBox& box, int height)
{
    return {height - box.bottom, height - box.top};
}

bool isVerticalSide(std::int64_t dx, std::int64_t dy)
{
    return dy != 0 && abs(dx) * subpixelScale < abs(dy);
}

bool isHorizontalSide(std::int64_t dx, std::int64_t dy)
{
    return dy == 0 && dx != 0;
}
} // namespace

bool hasWholeSides(const Rect& rect)
{
    auto r = normalized(rect);
    return isWhole(r.x) && isWhole(r.y) && isWhole(r.x + r.width)
           && isWhole(r.y + r.height);
}

std::optional<SubpixelBox> findAxisAlignedBox(const Vector<Polygon>& polygons)
{
    if (polygons.size() != 1)
        return std::nullopt;

    struct Corner
    {
        std::int64_t x, y;
    };

    auto corners = Vector<Corner> {};

    for (const auto& point: polygons[0])
    {
        auto corner = Corner {snapToSubpixel(point.x), snapToSubpixel(point.y)};

        if (corners.empty() || corner.x != corners.back().x
            || corner.y != corners.back().y)
            corners.add(corner);
    }

    if (corners.size() > 1 && corners.front().x == corners.back().x
        && corners.front().y == corners.back().y)
        corners.erase(corners.end() - 1, corners.end());

    if (corners.size() != 4)
        return std::nullopt;

    for (auto i = 0; i < 4; ++i)
    {
        auto from = corners[i];
        auto to = corners[(i + 1) % 4];
        auto dx = to.x - from.x;
        auto dy = to.y - from.y;
        auto horizontalFirst = isHorizontalSide(corners[1].x - corners[0].x,
                                                corners[1].y - corners[0].y);
        auto wantsHorizontal = (i % 2 == 0) == horizontalFirst;

        if (wantsHorizontal ? !isHorizontalSide(dx, dy) : !isVerticalSide(dx, dy))
            return std::nullopt;
    }

    auto box = SubpixelBox {corners[0].x, corners[0].y, corners[0].x, corners[0].y};

    for (const auto& c: corners)
    {
        box.left = std::min(box.left, c.x);
        box.right = std::max(box.right, c.x);
        box.bottom = std::min(box.bottom, c.y);
        box.top = std::max(box.top, c.y);
    }

    return box;
}

int crossedCoverage(const LineCoverage& column, const LineCoverage& row)
{
    if (row.plain == full)
        return column.widened;

    if (column.plain == full)
        return row.widened;

    return column.plain * row.plain / full;
}

RectCoverage coverageOfBox(const SubpixelBox& box, int width, int height)
{
    return coverageOf(boxAxisCoverage(box.left, box.right, width),
                      boxAxisCoverage(box.bottom, box.top, height));
}

Mask rasterizeBox(const SubpixelBox& box, int width, int height)
{
    return maskOf(coverageOfBox(box, width, height));
}

Mask rasterizeFillRect(const Rect& rect, int width, int height)
{
    return rasterizeFillRect(rect, PixelBox {0, 0, width, height}, height);
}

RectCoverage coverageOfFillRect(const Rect& rect, const PixelBox& box, int height)
{
    auto r = normalized(rect);
    return coverageOf(
        fillRectAxisCoverage(r.x, r.x + r.width, box.left, box.right - box.left),
        fillRectAxisCoverage(
            r.y, r.y + r.height, height - box.bottom, box.bottom - box.top));
}

Mask rasterizeFillRect(const Rect& rect, const PixelBox& box, int height)
{
    return maskOf(coverageOfFillRect(rect, box, height));
}

Rect quantizedFillRect(const Rect& rect)
{
    auto r = normalized(rect);
    auto quantized = [](double v)
    { return std::trunc(v * fillRectScale + 0.5) / fillRectScale; };
    auto left = quantized(r.x);
    auto bottom = quantized(r.y);
    return {left,
            bottom,
            quantized(r.x + r.width) - left,
            quantized(r.y + r.height) - bottom};
}

RectCoverage coverageOfBox(const SubpixelBox& box,
                           const Rect& clip,
                           int width,
                           int height,
                           const std::optional<PixelBox>& shadowedClip)
{
    auto c = normalized(clip);
    auto columns = clippedBoxAxis(box.left, box.right, c.x, c.x + c.width, width);
    auto rows = clippedBoxAxis(box.bottom, box.top, c.y, c.y + c.height, height);

    if (shadowedClip && !hasWholeSides(c))
    {
        auto adjust = [](AxisCoverage& axis,
                         const AxisRange& shape,
                         const AxisRange& pixels,
                         double clipLo,
                         double clipHi)
        {
            if (!takesClipsLastSide(shape, pixels))
                return;

            axis[shape.end - 1] =
                evenly(lastSideOf(clipLo, clipHi, pixels, axis.size()));
        };

        adjust(columns,
               pixelsBetween(box.left, box.right, subpixelScale),
               columnsOf(*shadowedClip),
               c.x,
               c.x + c.width);
        adjust(rows,
               pixelsBetween(box.bottom, box.top, subpixelScale),
               rowsFromBottom(*shadowedClip, height),
               c.y,
               c.y + c.height);
    }

    return coverageOf(std::move(columns), std::move(rows));
}

Mask rasterizeBox(const SubpixelBox& box,
                  const Rect& clip,
                  int width,
                  int height,
                  const std::optional<PixelBox>& shadowedClip)
{
    return maskOf(coverageOfBox(box, clip, width, height, shadowedClip));
}

RectCoverage coverageOfFillRect(const Rect& rect,
                                const Rect& clip,
                                int width,
                                int height,
                                const std::optional<PixelBox>& shadowedClip)
{
    auto r = normalized(rect);
    auto c = normalized(clip);

    auto axisOf = [&](double lo,
                      double hi,
                      double clipLo,
                      double clipHi,
                      int count,
                      const AxisRange& pixels)
    {
        auto axis = clippedAxis(fillRectSides(lo, hi, count),
                                fillRectSides(clipLo, clipHi, count));
        auto shape = pixelsBetween(quantizeFillRect(lo, 0, count),
                                   quantizeFillRect(hi, 0, count),
                                   fillRectScale);

        if (shadowedClip && !hasWholeSides(c) && takesClipsLastSide(shape, pixels))
            axis[shape.end - 1] = evenly(lastSideOf(clipLo, clipHi, pixels, count));

        return axis;
    };

    auto pixels = shadowedClip.value_or(PixelBox {});
    return coverageOf(
        axisOf(r.x, r.x + r.width, c.x, c.x + c.width, width, columnsOf(pixels)),
        axisOf(r.y,
               r.y + r.height,
               c.y,
               c.y + c.height,
               height,
               rowsFromBottom(pixels, height)));
}

Mask rasterizeFillRect(const Rect& rect,
                       const Rect& clip,
                       int width,
                       int height,
                       const std::optional<PixelBox>& shadowedClip)
{
    return maskOf(coverageOfFillRect(rect, clip, width, height, shadowedClip));
}
} // namespace eacp::Canvas
