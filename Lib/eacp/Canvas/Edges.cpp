#include "Edges.h"
#include "FixedPoint.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace eacp::Canvas
{
using namespace FixedPoint;

namespace
{
constexpr auto unit = subpixelScale;

struct SubpixelPoint
{
    std::int64_t x = 0;
    std::int64_t y = 0;
};

using Points = Vector<SubpixelPoint>;

std::int64_t firstMultipleAbove(std::int64_t v)
{
    return (floorDiv(v, unit) + 1) * unit;
}

std::int64_t firstMultipleBelow(std::int64_t v)
{
    return -(floorDiv(-v, unit) + 1) * unit;
}

// a + (b - a) * (v - va) / (vb - va) where that overflows, with v between va
// and vb: halved so no difference overflows, then by a fraction of 0 to 1.
double between(double a, double b, double v, double va, double vb)
{
    auto t = (v / 2.0 - va / 2.0) / (vb / 2.0 - va / 2.0);
    return a * (1.0 - t) + b * t;
}

bool isBelowSlopeResolution(std::int64_t minor, std::int64_t major)
{
    return abs(minor) * unit < abs(major);
}

class EdgeStepper
{
public:
    EdgeStepper(int widthToUse, int heightToUse)
        : width(widthToUse)
        , height(heightToUse)
    {
        pieces.width = width;
        pieces.height = height;
        pieces.rows.resize(height);
    }

    void addEdge(Point from, Point to);

    EdgePieces pieces;

private:
    struct ClippedEdge
    {
        double x0, y0, x1, y1;
    };

    void walk(SubpixelPoint from, SubpixelPoint to, bool topWasClipped);
    Points stepAlongMajorAxis(SubpixelPoint start,
                              SubpixelPoint end,
                              bool steep,
                              bool topWasClipped) const;
    Points addMinorCrossings(const Points& points,
                             SubpixelPoint start,
                             SubpixelPoint end,
                             bool steep) const;
    void addWithinCell(SubpixelPoint from, SubpixelPoint to);
    void addPiece(SubpixelPoint from, SubpixelPoint to);

    int width;
    int height;
};

void EdgeStepper::addEdge(Point from, Point to)
{
    auto top = (double) height;
    auto right = (double) width;

    if (from.y == to.y || std::max(from.y, to.y) <= 0.0
        || std::min(from.y, to.y) >= top)
        return;

    if (std::floor(from.y * unit + 0.5) == std::floor(to.y * unit + 0.5))
        return;

    auto xAtY = [&](double y)
    {
        auto x = from.x + (to.x - from.x) * (y - from.y) / (to.y - from.y);
        return std::isfinite(x) ? x : between(from.x, to.x, y, from.y, to.y);
    };

    auto clipY = [&](Point p)
    {
        if (p.y < 0.0)
            return Point {xAtY(0.0), 0.0};

        if (p.y > top)
            return Point {xAtY(top), top};

        return p;
    };

    auto a = clipY(from);
    auto b = clipY(to);
    auto parts = Vector<ClippedEdge> {{a.x, a.y, b.x, b.y}};

    for (auto bound: {0.0, right})
    {
        auto split = Vector<ClippedEdge> {};

        for (const auto& e: parts)
        {
            if ((e.x0 < bound) != (e.x1 < bound) && e.x0 != bound && e.x1 != bound)
            {
                auto y = e.y0 + (e.y1 - e.y0) * (bound - e.x0) / (e.x1 - e.x0);

                if (!std::isfinite(y))
                    y = between(e.y0, e.y1, bound, e.x0, e.x1);

                split.add({e.x0, e.y0, bound, y});
                split.add({bound, y, e.x1, e.y1});
            }
            else
                split.add(e);
        }

        parts = std::move(split);
    }

    for (auto e: parts)
    {
        if (e.x0 >= right && e.x1 >= right)
            e.x0 = e.x1 = right;

        if (e.x0 <= 0.0 && e.x1 <= 0.0)
            e.x0 = e.x1 = 0.0;

        auto topWasClipped =
            (e.y1 == top && to.y > top) || (e.y0 == top && from.y > top);
        walk({snapToSubpixel(e.x0), snapToSubpixel(e.y0)},
             {snapToSubpixel(e.x1), snapToSubpixel(e.y1)},
             topWasClipped);
    }
}

void EdgeStepper::walk(SubpixelPoint from, SubpixelPoint to, bool topWasClipped)
{
    auto dx = to.x - from.x;
    auto dy = to.y - from.y;

    if (dy == 0)
        return;

    auto steep = abs(dy) >= abs(dx);

    if (!steep && isBelowSlopeResolution(dy, dx))
    {
        auto midX = from.x + floorDiv(dx, 2);
        addWithinCell(from, {midX, from.y});
        addWithinCell({midX, from.y}, {midX, to.y});
        addWithinCell({midX, to.y}, to);
        return;
    }

    if (steep && isBelowSlopeResolution(dx, dy))
    {
        auto midY = from.y + floorDiv(dy, 2);
        addWithinCell(from, {from.x, midY});
        addWithinCell({to.x, midY}, to);
        return;
    }

    auto upward = from.y <= to.y;
    auto points = upward ? stepAlongMajorAxis(from, to, steep, topWasClipped)
                         : stepAlongMajorAxis(to, from, steep, topWasClipped);

    if (!upward)
        std::reverse(points.begin(), points.end());

    for (auto i = 1; i < points.size(); ++i)
        addWithinCell(points[i - 1], points[i]);
}

Points EdgeStepper::stepAlongMajorAxis(SubpixelPoint start,
                                       SubpixelPoint end,
                                       bool steep,
                                       bool topWasClipped) const
{
    auto points = Points {start};
    auto dx = end.x - start.x;
    auto dy = end.y - start.y;

    if (steep)
    {
        auto slope = (dx * unit) / abs(dy);
        auto xAt = [&](std::int64_t y)
        { return start.x + ((slope * abs(y - start.y)) >> subpixelBits); };

        for (auto y = firstMultipleAbove(start.y); y < end.y; y += unit)
            points.add({xAt(y), y});

        points.add({xAt(end.y), end.y});
    }
    else
    {
        auto slope = (dy * unit) / abs(dx);
        auto yAt = [&](std::int64_t x)
        { return start.y + ((slope * abs(x - start.x)) >> subpixelBits); };

        if (end.x > start.x)
            for (auto x = firstMultipleAbove(start.x); x < end.x; x += unit)
                points.add({x, yAt(x)});
        else
            for (auto x = firstMultipleBelow(start.x); x > end.x; x -= unit)
                points.add({x, yAt(x)});

        auto endsAtClippedTop = topWasClipped && end.y == height * unit;
        points.add({end.x, endsAtClippedTop ? yAt(end.x) : end.y});
    }

    if (dx == 0 || dy == 0)
        return points;

    return addMinorCrossings(points, start, end, steep);
}

Points EdgeStepper::addMinorCrossings(const Points& points,
                                      SubpixelPoint start,
                                      SubpixelPoint end,
                                      bool steep) const
{
    auto dx = end.x - start.x;
    auto dy = end.y - start.y;
    auto inverseSlope = steep ? (dy * unit) / abs(dx) : (dx * unit) / abs(dy);
    auto out = Points {points[0]};

    for (auto i = 1; i < points.size(); ++i)
    {
        auto a = points[i - 1];
        auto b = points[i];

        if (steep)
        {
            auto [lo, hi] = std::minmax(a.x, b.x);

            for (auto x = firstMultipleAbove(lo); x < hi; x += unit)
            {
                auto y = start.y + floorDiv(inverseSlope * abs(x - start.x), unit);
                out.add({x, std::clamp(y, std::min(a.y, b.y), std::max(a.y, b.y))});
            }
        }
        else
        {
            auto [lo, hi] = std::minmax(a.y, b.y);

            for (auto y = firstMultipleAbove(lo); y < hi; y += unit)
            {
                auto x = start.x + floorDiv(inverseSlope * abs(y - start.y), unit);
                out.add({std::clamp(x, std::min(a.x, b.x), std::max(a.x, b.x)), y});
            }
        }

        out.add(b);
    }

    return out;
}

void EdgeStepper::addWithinCell(SubpixelPoint from, SubpixelPoint to)
{
    struct Cut
    {
        std::int64_t alongNumerator, alongDenominator;
        std::int64_t x, y;
    };

    auto cuts = Vector<Cut> {};
    auto dx = to.x - from.x;
    auto dy = to.y - from.y;
    auto [xLo, xHi] = std::minmax(from.x, to.x);
    auto [yLo, yHi] = std::minmax(from.y, to.y);

    for (auto x = firstMultipleAbove(xLo); x < xHi; x += unit)
    {
        auto t = x - from.x;
        cuts.add({abs(t), abs(dx), x, from.y + floorDiv(dy * t, dx)});
    }

    for (auto y = firstMultipleAbove(yLo); y < yHi; y += unit)
    {
        auto t = y - from.y;
        cuts.add({abs(t), abs(dy), from.x + floorDiv(dx * t, dy), y});
    }

    std::sort(cuts.begin(),
              cuts.end(),
              [](const Cut& a, const Cut& b)
              {
                  auto along = compareFractions(a.alongNumerator,
                                                a.alongDenominator,
                                                b.alongNumerator,
                                                b.alongDenominator);

                  if (along != 0)
                      return along < 0;

                  return std::tie(a.x, a.y) < std::tie(b.x, b.y);
              });

    auto previous = from;

    for (const auto& cut: cuts)
    {
        auto point = SubpixelPoint {cut.x, cut.y};
        addPiece(previous, point);
        previous = point;
    }

    addPiece(previous, to);
}

void EdgeStepper::addPiece(SubpixelPoint from, SubpixelPoint to)
{
    if (from.y == to.y)
        return;

    auto row = floorDiv(std::min(from.y, to.y), unit);

    if (row < 0 || row >= height)
        return;

    auto right = width * unit;
    pieces.rows[(int) row].add({std::clamp(from.x, std::int64_t {0}, right),
                                from.y,
                                std::clamp(to.x, std::int64_t {0}, right),
                                to.y});
}
} // namespace

std::int64_t snapToSubpixel(double v)
{
    constexpr auto limit = 1073741824.0;

    if (std::isnan(v))
        return 0;

    return (std::int64_t) std::floor(std::clamp(v, -limit, limit) * subpixelScale
                                     + 0.5);
}

EdgePieces buildEdgePieces(const Vector<Polygon>& polygons, int width, int height)
{
    auto stepper = EdgeStepper {width, height};

    for (const auto& polygon: polygons)
        for (auto i = 0; i < polygon.size(); ++i)
            stepper.addEdge(polygon[i], polygon[(i + 1) % polygon.size()]);

    return std::move(stepper.pieces);
}
} // namespace eacp::Canvas
