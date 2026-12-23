#include "Glyph.h"
#include "Coverage.h"
#include "Edges.h"
#include "Flatten.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace eacp::Canvas
{
namespace
{
constexpr auto sizeOfOnePhase = 100.0 / 3.0;
constexpr auto maxPhases = 5;
constexpr auto positionBias = 0.001;

constexpr auto maxQuadSecondDifference = 0.8;
constexpr auto maxHalvings = 16;

constexpr auto outsetPerPixelOfSize = 0.0058083;
constexpr auto outsetPerPixelOfSizePerLevel = 0.0025;
constexpr auto maxOutset = 0.3002;
constexpr auto smoothingLevelThresholds =
    std::array {1.0 / 8, 3.0 / 8, 5.0 / 8, 7.0 / 8};

Point lerp(Point a, Point b, double t)
{
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

double largestSecondDifference(Point p0, Point p1, Point p2)
{
    return std::max(std::abs(p0.x - 2 * p1.x + p2.x),
                    std::abs(p0.y - 2 * p1.y + p2.y));
}

void addQuad(Point p0, Point p1, Point p2, int depth, Polygon& out)
{
    if (depth >= maxHalvings
        || largestSecondDifference(p0, p1, p2) <= maxQuadSecondDifference)
    {
        out.add(p2);
        return;
    }

    auto a = lerp(p0, p1, 0.5);
    auto b = lerp(p1, p2, 0.5);
    auto middle = lerp(a, b, 0.5);
    addQuad(p0, a, middle, depth + 1, out);
    addQuad(middle, b, p2, depth + 1, out);
}

void addCubic(Point p0, Point p1, Point p2, Point p3, int depth, Polygon& out)
{
    auto flatEnough =
        largestSecondDifference(p0, p1, p2) <= maxQuadSecondDifference
        && largestSecondDifference(p1, p2, p3) <= maxQuadSecondDifference;

    if (depth >= maxHalvings || flatEnough)
    {
        out.add(p3);
        return;
    }

    auto a = lerp(p0, p1, 0.5);
    auto b = lerp(p1, p2, 0.5);
    auto c = lerp(p2, p3, 0.5);
    auto d = lerp(a, b, 0.5);
    auto e = lerp(b, c, 0.5);
    auto middle = lerp(d, e, 0.5);
    addCubic(p0, a, d, middle, depth + 1, out);
    addCubic(middle, e, c, p3, depth + 1, out);
}

double decodeSRGB(double channel)
{
    auto c = std::clamp(channel, 0.0, 1.0);
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double sign(double v)
{
    return v > 0.0 ? 1.0 : (v < 0.0 ? -1.0 : 0.0);
}

bool samePoint(Point a, Point b)
{
    return a.x == b.x && a.y == b.y;
}

Polygon withoutRepeats(const Polygon& polygon)
{
    auto points = Polygon {};

    for (const auto& p: polygon)
        if (points.empty() || !samePoint(points.back(), p))
            points.add(p);

    while (points.size() > 1 && samePoint(points.back(), points.front()))
        points.erase(points.end() - 1, points.end());

    return points;
}

double doubledSignedArea(const Vector<Polygon>& contours)
{
    auto area = 0.0;

    for (const auto& contour: contours)
        for (auto i = 0; i < contour.size(); ++i)
        {
            const auto& a = contour[i];
            const auto& b = contour[(i + 1) % contour.size()];
            area += a.x * b.y - b.x * a.y;
        }

    return area;
}
} // namespace

int subpixelPhases(double size)
{
    if (size <= 0.0)
        return maxPhases;

    return std::clamp((int) std::ceil(sizeOfOnePhase / size), 1, maxPhases);
}

Point glyphOrigin(Point pen, double size)
{
    auto phases = (double) subpixelPhases(size);
    return {std::floor((pen.x + positionBias) * phases) / phases,
            std::floor(pen.y + positionBias)};
}

int smoothingLevelOf(double red, double green, double blue)
{
    auto luminance = 0.2126 * decodeSRGB(red) + 0.7152 * decodeSRGB(green)
                     + 0.0722 * decodeSRGB(blue);
    return (int) std::count_if(smoothingLevelThresholds.begin(),
                               smoothingLevelThresholds.end(),
                               [&](double threshold)
                               { return luminance >= threshold; });
}

double smoothingOutset(double size, int level)
{
    auto perPixelOfSize = outsetPerPixelOfSize
                          + outsetPerPixelOfSizePerLevel * std::clamp(level, 0, 4);
    return std::min(size * perPixelOfSize, maxOutset);
}

Vector<Polygon>
    flattenGlyph(const Path& outline, const GlyphStyle& style, Point origin)
{
    auto scale = style.size / style.outlineEm;
    auto place = [&](Point p)
    { return Point {origin.x + p.x * scale, origin.y + p.y * scale}; };

    auto polygons = Vector<Polygon> {};
    auto current = Polygon {};

    auto finish = [&]
    {
        if (current.size() > 1)
            polygons.add(std::move(current));

        current = {};
    };

    for (const auto& element: outline.getElements())
    {
        const auto& p = element.points;

        switch (element.verb)
        {
            case Verb::move:
                finish();
                current.add(place(p[0]));
                break;
            case Verb::line:
                current.add(place(p[0]));
                break;
            case Verb::quad:
                addQuad(current.back(), place(p[0]), place(p[1]), 0, current);
                break;
            case Verb::cubic:
                addCubic(current.back(),
                         place(p[0]),
                         place(p[1]),
                         place(p[2]),
                         0,
                         current);
                break;
            case Verb::close:
                finish();
                break;
        }
    }

    finish();
    return polygons;
}

Vector<Polygon> smoothGlyph(const Vector<Polygon>& contours, double outset)
{
    auto distinct = Vector<Polygon> {};

    for (const auto& polygon: contours)
        if (auto contour = withoutRepeats(polygon); contour.size() > 1)
            distinct.add(std::move(contour));

    auto outward = doubledSignedArea(distinct) < 0.0 ? 1.0 : -1.0;

    auto offsetOf = [&](Point from, Point to)
    {
        return Point {outset * outward * sign(from.y - to.y),
                      outset * outward * sign(to.x - from.x)};
    };

    auto out = Vector<Polygon> {};

    for (const auto& contour: distinct)
    {
        auto polygon = Polygon {};
        auto count = contour.size();

        for (auto i = 0; i < count; ++i)
        {
            const auto& previous = contour[(i + count - 1) % count];
            const auto& point = contour[i];
            const auto& next = contour[(i + 1) % count];
            auto incoming = offsetOf(previous, point);
            auto outgoing = offsetOf(point, next);

            polygon.add({point.x + incoming.x, point.y + incoming.y + outset});

            if (incoming.x != outgoing.x || incoming.y != outgoing.y)
                polygon.add({point.x + outgoing.x, point.y + outgoing.y + outset});
        }

        out.add(std::move(polygon));
    }

    return out;
}

Mask rasterizeGlyph(
    const Path& outline, const GlyphStyle& style, Point pen, int width, int height)
{
    auto contours = flattenGlyph(outline, style, glyphOrigin(pen, style.size));

    if (style.smoothing)
        contours =
            smoothGlyph(contours, smoothingOutset(style.size, style.smoothingLevel));

    return accumulateCoverage(buildEdgePieces(contours, width, height),
                              FillRule::nonZero);
}
} // namespace eacp::Canvas
