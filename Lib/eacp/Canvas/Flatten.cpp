#include "Flatten.h"

#include <algorithm>
#include <cmath>

namespace eacp::Canvas
{
namespace
{
constexpr auto maxSubdivisionDepth = 16;

struct Cubic
{
    Point p0, p1, p2, p3;
};

Point midpoint(Point a, Point b)
{
    return {(a.x + b.x) / 2, (a.y + b.y) / 2};
}

double secondDifference(const Cubic& c)
{
    auto ax = c.p0.x - 2 * c.p1.x + c.p2.x;
    auto ay = c.p0.y - 2 * c.p1.y + c.p2.y;
    auto bx = c.p1.x - 2 * c.p2.x + c.p3.x;
    auto by = c.p1.y - 2 * c.p2.y + c.p3.y;
    return std::max({std::abs(ax), std::abs(ay), std::abs(bx), std::abs(by)});
}

void subdivide(const Cubic& c, double tolerance, int depth, Polygon& out)
{
    if (depth >= maxSubdivisionDepth || secondDifference(c) <= tolerance)
    {
        out.add(c.p3);
        return;
    }

    auto a = midpoint(c.p0, c.p1);
    auto b = midpoint(c.p1, c.p2);
    auto e = midpoint(c.p2, c.p3);
    auto d = midpoint(a, b);
    auto f = midpoint(b, e);
    auto m = midpoint(d, f);
    subdivide({c.p0, a, d, m}, tolerance, depth + 1, out);
    subdivide({m, f, e, c.p3}, tolerance, depth + 1, out);
}

Cubic elevate(Point p0, Point control, Point end)
{
    auto twoThirds = 2.0 / 3.0;
    return {p0,
            {p0.x + twoThirds * (control.x - p0.x),
             p0.y + twoThirds * (control.y - p0.y)},
            {end.x + twoThirds * (control.x - end.x),
             end.y + twoThirds * (control.y - end.y)},
            end};
}
} // namespace

Vector<Polygon> flatten(const Path& path, double tolerance)
{
    auto polygons = Vector<Polygon> {};
    auto current = Polygon {};

    if (!isFinite(path))
        return polygons;

    auto finish = [&]
    {
        if (current.size() > 1)
            polygons.add(std::move(current));

        current = {};
    };

    for (const auto& element: path.getElements())
    {
        const auto& p = element.points;

        switch (element.verb)
        {
            case Verb::move:
                finish();
                current.add(p[0]);
                break;
            case Verb::line:
                current.add(p[0]);
                break;
            case Verb::quad:
                subdivide(
                    elevate(current.back(), p[0], p[1]), tolerance, 0, current);
                break;
            case Verb::cubic:
                subdivide({current.back(), p[0], p[1], p[2]}, tolerance, 0, current);
                break;
            case Verb::close:
                finish();
                break;
        }
    }

    finish();
    return polygons;
}

bool hasFinitePoints(const Polygon& polygon)
{
    auto isFinitePoint = [](const Point& point) { return isFinite(point); };
    return std::all_of(polygon.begin(), polygon.end(), isFinitePoint);
}

bool haveFinitePoints(const Vector<Polygon>& polygons)
{
    return std::all_of(polygons.begin(), polygons.end(), hasFinitePoints);
}

Vector<Polygon> finitePolygons(const Vector<Polygon>& polygons)
{
    auto finite = Vector<Polygon> {};

    for (const auto& polygon: polygons)
        if (hasFinitePoints(polygon))
            finite.add(polygon);

    return finite;
}
} // namespace eacp::Canvas
