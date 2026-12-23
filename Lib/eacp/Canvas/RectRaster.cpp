#include "RectRaster.h"
#include "FixedPoint.h"

#include <algorithm>
#include <cmath>

namespace eacp::Canvas
{
using namespace FixedPoint;

namespace
{
constexpr auto eightBitShift = subpixelBits - 8;
constexpr auto full = 255;

struct AxisCoverage
{
    Vector<int> plain;
    Vector<int> widened;
};

AxisCoverage boxAxisCoverage(std::int64_t lo, std::int64_t hi, int count)
{
    auto axis = AxisCoverage {};
    axis.plain.resize(count, 0);
    axis.widened.resize(count, 0);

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

        axis.plain[p] = std::max(b - a, 0);
        axis.widened[p] = std::max(widenedB - a, 0);
    }

    return axis;
}

Vector<int> fillRectAxisCoverage(double lo, double hi, int count)
{
    constexpr auto scale = 256;
    auto quantize = [&](double v)
    {
        auto limited = std::clamp(v, -1.0, count + 1.0);
        return (std::int64_t) std::floor(limited * scale + 0.5);
    };

    auto qLo = quantize(lo);
    auto qHi = quantize(hi);
    auto axis = Vector<int> {};
    axis.resize(count, 0);

    for (auto p = 0; p < count; ++p)
    {
        auto covered = std::min(qHi, (std::int64_t) (p + 1) * scale)
                       - std::max(qLo, (std::int64_t) p * scale);
        axis[p] = (int) std::max(covered - 1, std::int64_t {0});
    }

    return axis;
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

Mask rasterizeBox(const SubpixelBox& box, int width, int height)
{
    auto columns = boxAxisCoverage(box.left, box.right, width);
    auto rows = boxAxisCoverage(box.bottom, box.top, height);
    auto mask = Mask {width, height};

    for (auto row = 0; row < height; ++row)
    {
        for (auto x = 0; x < width; ++x)
        {
            auto value = 0;

            if (rows.plain[row] == full)
                value = columns.widened[x];
            else if (columns.plain[x] == full)
                value = rows.widened[row];
            else
                value = columns.plain[x] * rows.plain[row] / full;

            mask.at(x, height - 1 - row) = (std::uint8_t) value;
        }
    }

    return mask;
}

Mask rasterizeFillRect(const Rect& rect, int width, int height)
{
    auto left = std::min(rect.x, rect.x + rect.width);
    auto right = std::max(rect.x, rect.x + rect.width);
    auto bottom = std::min(rect.y, rect.y + rect.height);
    auto top = std::max(rect.y, rect.y + rect.height);
    auto columns = fillRectAxisCoverage(left, right, width);
    auto rows = fillRectAxisCoverage(bottom, top, height);
    auto mask = Mask {width, height};

    for (auto row = 0; row < height; ++row)
        for (auto x = 0; x < width; ++x)
            mask.at(x, height - 1 - row) =
                (std::uint8_t) std::min(columns[x] * rows[row] / full, full);

    return mask;
}
} // namespace eacp::Canvas
