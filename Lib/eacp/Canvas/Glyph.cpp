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

constexpr auto maxSecondDerivative = 1.6;
constexpr auto quadSecondDerivativePerSecondDifference = 2.0;
constexpr auto cubicSecondDerivativePerSecondDifference = 6.0;
constexpr auto maxHalvings = 16;

constexpr auto outsetPerPixelOfSize = 0.0058083;
constexpr auto outsetPerPixelOfSizePerLevel = 0.0025;
constexpr auto maxOutset = 0.3002;
constexpr auto smoothingLevelThresholds =
    std::array {1.0 / 8, 3.0 / 8, 5.0 / 8, 7.0 / 8};

constexpr auto smallestFittedSize = 7.0;
constexpr auto largestFittedSize = 18.0;
constexpr auto xHeightRoundingBiasPerPixelOfSize = 0.0175;
constexpr auto minCapBandStretch = 0.75;
constexpr auto maxCapBandStretchOverLowerBand = 0.30;

constexpr auto preferredRisePerPixelOfSize = 0.01513;
constexpr auto unfittedCapLoweringCostPerPixelOfSize = 0.016;
constexpr auto narrowestFittedBand = 1.0 / 256;

double roundHalfUp(double v)
{
    return std::floor(v + 0.5);
}

struct ZonePlacement
{
    double xHeight = 0.0;
    std::optional<double> capHeight;
    double cost = 0.0;
};

bool capStands(double lowerStretch, double upperStretch)
{
    return upperStretch >= minCapBandStretch
           && upperStretch - lowerStretch <= maxCapBandStretchOverLowerBand;
}

bool capStandsSmoothed(double x,
                       double c,
                       double fittedX,
                       double fittedCap,
                       double knot,
                       double thickening)
{
    auto upperBand = c - x - knot - thickening;

    if (upperBand <= 0.0)
        return false;

    return capStands((fittedX - thickening - knot) / (x - knot),
                     (fittedCap - fittedX - knot - thickening) / upperBand);
}

ZonePlacement placeZones(
    double x, double c, double fittedX, double fittedCap, double knot, double size)
{
    auto lowerBand = x - knot;
    auto upperBand = c - x - knot;
    auto lowerStretch = (fittedX - knot) / lowerBand;
    auto upperStretch = (fittedCap - fittedX - knot) / upperBand;
    auto rise = std::abs(fittedX - x - preferredRisePerPixelOfSize * size);

    if (capStands(lowerStretch, upperStretch))
        return {fittedX, fittedCap, rise / lowerBand + std::abs(upperStretch - 1)};

    auto capCost = fittedX > x
                       ? std::abs(roundHalfUp(c - x) - (c - x))
                       : x + unfittedCapLoweringCostPerPixelOfSize * size - fittedX;
    return {fittedX, std::nullopt, rise / lowerBand + capCost / upperBand};
}

struct ShiftKnot
{
    double y = 0.0;
    double shift = 0.0;
};

double shiftAt(const std::array<ShiftKnot, 5>& knots, double y)
{
    if (y <= knots.front().y)
        return knots.front().shift;

    for (auto i = 1; i < (int) knots.size(); ++i)
    {
        const auto& a = knots[(size_t) i - 1];
        const auto& b = knots[(size_t) i];

        if (y <= b.y)
            return b.y == a.y
                       ? b.shift
                       : a.shift + (b.shift - a.shift) * (y - a.y) / (b.y - a.y);
    }

    return knots.back().shift;
}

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
    auto flatEnough =
        quadSecondDerivativePerSecondDifference * largestSecondDifference(p0, p1, p2)
        <= maxSecondDerivative;

    if (depth >= maxHalvings || flatEnough)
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
    auto flatEnough = cubicSecondDerivativePerSecondDifference
                          * std::max(largestSecondDifference(p0, p1, p2),
                                     largestSecondDifference(p1, p2, p3))
                      <= maxSecondDerivative;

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
    if (!(size > 0.0))
        return maxPhases;

    return (int) std::clamp(
        std::ceil(sizeOfOnePhase / size), 1.0, (double) maxPhases);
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

namespace
{
template <typename Place>
Vector<Polygon> flattenPlaced(const Path& outline, const Place& place)
{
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

struct CurvePiece
{
    int count = 2;
    std::array<Point, 4> points {};

    Point start() const { return points[0]; }
    Point end() const { return points[(size_t) count - 1]; }
};

Vector<Vector<CurvePiece>> curvePiecesOf(const Path& outline, double scale)
{
    auto contours = Vector<Vector<CurvePiece>> {};
    auto current = Vector<CurvePiece> {};
    auto last = Point {};
    auto start = Point {};
    auto scaled = [&](Point p) { return Point {p.x * scale, p.y * scale}; };

    auto finish = [&]
    {
        if (!samePoint(last, start))
            current.add({2, {last, start}});

        if (!current.empty())
            contours.add(std::move(current));

        current = {};
    };

    for (const auto& element: outline.getElements())
    {
        const auto& p = element.points;

        switch (element.verb)
        {
            case Verb::move:
                if (!current.empty())
                    finish();
                start = last = scaled(p[0]);
                break;
            case Verb::line:
                if (!samePoint(last, scaled(p[0])))
                    current.add({2, {last, scaled(p[0])}});
                last = scaled(p[0]);
                break;
            case Verb::quad:
                current.add({3, {last, scaled(p[0]), scaled(p[1])}});
                last = scaled(p[1]);
                break;
            case Verb::cubic:
                current.add({4, {last, scaled(p[0]), scaled(p[1]), scaled(p[2])}});
                last = scaled(p[2]);
                break;
            case Verb::close:
                finish();
                break;
        }
    }

    if (!current.empty())
        finish();

    return contours;
}

// Smoothing moves each curve piece whole, by the offset its chord's outward
// normal gives, and the fit then moves the smoothed pieces' points, before any
// curve is flattened.
Vector<Polygon> smoothedFittedContours(const Path& outline,
                                       const GlyphStyle& style,
                                       const FittedZones& zones,
                                       Point origin)
{
    auto outset = zones.thickening / 2;
    auto contours = curvePiecesOf(outline, style.size / style.outlineEm);
    auto area = 0.0;

    for (const auto& contour: contours)
        for (const auto& piece: contour)
            area +=
                piece.start().x * piece.end().y - piece.end().x * piece.start().y;

    auto outward = area < 0.0 ? 1.0 : -1.0;
    auto offsetOf = [&](const CurvePiece& piece)
    {
        return Point {outset * outward * sign(piece.start().y - piece.end().y),
                      outset * outward * sign(piece.end().x - piece.start().x)
                          + outset};
    };

    auto moved = [&](Point p, Point by)
    {
        auto y = p.y + by.y;
        return Point {origin.x + p.x + by.x,
                      origin.y + fitHeight(zones, y - outset) + outset};
    };

    auto polygons = Vector<Polygon> {};

    for (const auto& contour: contours)
    {
        auto polygon = Polygon {};
        auto count = contour.size();

        for (auto i = 0; i < count; ++i)
        {
            const auto& piece = contour[i];
            auto incoming = offsetOf(contour[(i + count - 1) % count]);
            auto outgoing = offsetOf(piece);
            auto turns = incoming.x != outgoing.x || incoming.y != outgoing.y;

            if (polygon.empty() || turns)
                polygon.add(moved(piece.start(), incoming));

            if (turns)
                polygon.add(moved(piece.start(), outgoing));

            auto from = polygon.back();
            const auto& p = piece.points;

            if (piece.count == 2)
                polygon.add(moved(p[1], outgoing));
            else if (piece.count == 3)
                addQuad(
                    from, moved(p[1], outgoing), moved(p[2], outgoing), 0, polygon);
            else
                addCubic(from,
                         moved(p[1], outgoing),
                         moved(p[2], outgoing),
                         moved(p[3], outgoing),
                         0,
                         polygon);
        }

        polygons.add(std::move(polygon));
    }

    return polygons;
}
} // namespace

Vector<Polygon>
    flattenGlyph(const Path& outline, const GlyphStyle& style, Point origin)
{
    auto scale = style.size / style.outlineEm;
    return flattenPlaced(
        outline,
        [&](Point p)
        { return Point {origin.x + p.x * scale, origin.y + p.y * scale}; });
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

bool isFittedSize(double size)
{
    return size == std::floor(size) && size >= smallestFittedSize
           && size <= largestFittedSize;
}

FittedZones fitZones(
    double xHeight, double capHeight, double fontTop, double size, double thickening)
{
    auto x = xHeight + thickening;
    auto c = capHeight + thickening;
    auto band = (capHeight - xHeight) / 2;
    auto zones = FittedZones {xHeight,
                              capHeight,
                              fontTop,
                              thickening,
                              x,
                              c,
                              band,
                              xHeight + band - thickening};

    if (band <= 0.0 || band >= x)
        return zones;

    auto fittedX =
        std::floor(xHeight + xHeightRoundingBiasPerPixelOfSize * size + 0.5);
    auto lowerStretch = (fittedX - band) / (x - band);
    zones.fittedXHeight = fittedX;

    for (auto fittedCap: {std::ceil(c), std::floor(c)})
    {
        auto bandStretch = (fittedCap - fittedX - band) / band;

        if (bandStretch >= minCapBandStretch
            && bandStretch - lowerStretch <= maxCapBandStretchOverLowerBand)
        {
            zones.fittedCapHeight = fittedCap;
            break;
        }
    }

    return zones;
}

FittedZones fitZonesSecond(double xHeight,
                           double capHeight,
                           double fontTop,
                           double size,
                           double knotWidth,
                           double thickening)
{
    auto knot = std::min(knotWidth * size, (capHeight - xHeight) / 2);
    auto zones = FittedZones {xHeight,
                              capHeight,
                              fontTop,
                              thickening,
                              xHeight + thickening,
                              capHeight + thickening,
                              knot,
                              std::max(xHeight, capHeight - knot - thickening)};

    if (capHeight - xHeight < narrowestFittedBand
        || xHeight - knot < narrowestFittedBand)
        return zones;

    auto place = [&](double fittedX, double fittedCap)
    { return placeZones(xHeight, capHeight, fittedX, fittedCap, knot, size); };

    auto raise = 2 * preferredRisePerPixelOfSize * size;
    auto raised =
        place(roundHalfUp(xHeight + raise), roundHalfUp(capHeight + raise));
    auto plain = place(roundHalfUp(xHeight), roundHalfUp(capHeight));
    auto takesRaised = raised.xHeight == plain.xHeight || raised.cost <= plain.cost;
    const auto& chosen = takesRaised ? raised : plain;

    zones.fittedXHeight = chosen.xHeight;

    if (chosen.capHeight
        && capStandsSmoothed(
            xHeight, capHeight, chosen.xHeight, *chosen.capHeight, knot, thickening))
        zones.fittedCapHeight = *chosen.capHeight;

    return zones;
}

std::optional<FittedZones> fittedZonesFor(const GlyphStyle& style)
{
    if (!style.zones || !isFittedSize(style.size))
        return std::nullopt;

    auto scale = style.size / style.outlineEm;
    auto thickening = style.smoothing
                          ? 2 * smoothingOutset(style.size, style.smoothingLevel)
                          : 0.0;

    if (style.zones->fit == GlyphFit::second)
        return fitZonesSecond(style.zones->xHeightTop * scale,
                              style.zones->capTop * scale,
                              style.zones->fontTop * scale,
                              style.size,
                              style.zones->knotWidth,
                              thickening);

    return fitZones(style.zones->xHeightTop * scale,
                    style.zones->capTop * scale,
                    style.zones->fontTop * scale,
                    style.size,
                    thickening);
}

double fitHeight(const FittedZones& zones, double y)
{
    auto t = zones.thickening;
    auto capShift = zones.fittedCapHeight - zones.capHeight - t;
    auto knots = std::array<ShiftKnot, 5> {
        ShiftKnot {zones.lowerKnot, 0.0},
        ShiftKnot {zones.xHeight, zones.fittedXHeight - zones.xHeight - t},
        ShiftKnot {zones.upperKnot, capShift},
        ShiftKnot {zones.capHeight, capShift},
        ShiftKnot {std::max(zones.fontTop, zones.capHeight), 0.0}};

    return y + shiftAt(knots, y);
}

namespace
{
Vector<Polygon>
    placedGlyphContours(const Path& outline, const GlyphStyle& style, Point origin)
{
    auto zones = fittedZonesFor(style);

    if (zones && style.smoothing)
        return smoothedFittedContours(outline, style, *zones, origin);

    if (zones)
    {
        auto scale = style.size / style.outlineEm;
        return flattenPlaced(outline,
                             [&](Point p)
                             {
                                 return Point {origin.x + p.x * scale,
                                               origin.y
                                                   + fitHeight(*zones, p.y * scale)};
                             });
    }

    auto contours = flattenGlyph(outline, style, origin);

    if (style.smoothing)
        return smoothGlyph(contours,
                           smoothingOutset(style.size, style.smoothingLevel));

    return contours;
}
} // namespace

Vector<Polygon>
    glyphContours(const Path& outline, const GlyphStyle& style, Point origin)
{
    auto drawable = style.size > 0.0 && std::isfinite(style.size)
                    && style.outlineEm > 0.0 && std::isfinite(style.outlineEm)
                    && isFinite(origin) && isFinite(outline);

    if (!drawable)
        return {};

    auto contours = placedGlyphContours(outline, style, origin);

    for (const auto& contour: contours)
        for (auto point: contour)
            if (!isFinite(point))
                return {};

    return contours;
}

Mask rasterizeGlyph(
    const Path& outline, const GlyphStyle& style, Point pen, int width, int height)
{
    return accumulateCoverage(
        buildEdgePieces(glyphContours(outline, style, glyphOrigin(pen, style.size)),
                        width,
                        height),
        FillRule::nonZero);
}
} // namespace eacp::Canvas
