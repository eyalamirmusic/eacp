#include "RepeatedGradient.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace eacp::UI
{
namespace
{
// The canvas's ramp goes through the stops once for each of its cells.
constexpr auto mostStopsTimesCells = (double) (1 << 26);

// Keeps rounding from taking a length past the cells it is meant to fill.
constexpr auto justUnderOne = 1.0 - 1e-9;

std::array<Canvas::Point, 4> cornersOf(const Canvas::Rect& rect)
{
    auto right = rect.x + rect.width;
    auto top = rect.y + rect.height;

    return {{{rect.x, rect.y}, {right, rect.y}, {rect.x, top}, {right, top}}};
}

Canvas::GradientStop clampedStop(const Canvas::GradientStop& stop)
{
    return {stop.location,
            Canvas::unitInterval(stop.red),
            Canvas::unitInterval(stop.green),
            Canvas::unitInterval(stop.blue),
            Canvas::unitInterval(stop.alpha)};
}

bool isEarlier(const Canvas::GradientStop& a, const Canvas::GradientStop& b)
{
    return a.location < b.location;
}

Canvas::GradientStop
    between(const Canvas::GradientStop& a, const Canvas::GradientStop& b, double t)
{
    auto amount = (t - a.location) / (b.location - a.location);

    return {t,
            std::lerp(a.red, b.red, amount),
            std::lerp(a.green, b.green, amount),
            std::lerp(a.blue, b.blue, amount),
            std::lerp(a.alpha, b.alpha, amount)};
}
} // namespace

RepeatedGradient::RepeatedGradient(const CanvasGradient& period,
                                   bool isReflectedToUse)
    : kind(period.kind)
    , isReflected(isReflectedToUse)
{
    stops.reserve(period.stops.size());

    for (const auto& stop: period.stops)
        stops.add(clampedStop(stop));

    std::stable_sort(stops.begin(), stops.end(), isEarlier);

    if (kind == Gradient::Kind::Radial)
        placeRadial(period);
    else
        placeLinear(period);
}

void RepeatedGradient::placeLinear(const CanvasGradient& period)
{
    auto field = Canvas::LinearField {period.start, period.end, period.toCanvas};
    auto periodsPerPixel = std::hypot(field.perX, field.perY);

    if (!(periodsPerPixel > 0.0) || !std::isfinite(periodsPerPixel))
        return;

    periodLength = 1.0 / periodsPerPixel;
    direction = {field.perX * periodLength, field.perY * periodLength};
    originDistance = field.atZero * periodLength;
}

void RepeatedGradient::placeRadial(const CanvasGradient& period)
{
    auto r = period.radius;
    auto map =
        period.toCanvas.after({r, 0.0, 0.0, r, period.start.x, period.start.y});

    if (std::hypot(map.c, map.d) > std::hypot(map.a, map.b))
        map = {map.c, map.d, map.a, map.b, map.tx, map.ty};

    fromUnitCircle = map;
    periodLength = std::hypot(map.a, map.b);
}

double RepeatedGradient::distanceFromCentre(Canvas::Point point) const
{
    const auto& map = fromUnitCircle;
    auto determinant = map.a * map.d - map.b * map.c;
    auto x = point.x - map.tx;
    auto y = point.y - map.ty;

    return std::hypot(map.d * x - map.c * y, map.a * y - map.b * x)
           / std::abs(determinant) * periodLength;
}

RepeatedGradient::Range RepeatedGradient::rangeOver(const Canvas::Rect& area) const
{
    auto corners = cornersOf(area);
    auto isRadial = kind == Gradient::Kind::Radial;

    auto distanceTo = [&](Canvas::Point point)
    {
        return isRadial ? distanceFromCentre(point)
                        : point.x * direction.x + point.y * direction.y;
    };

    auto range = Range {distanceTo(corners[0]), distanceTo(corners[0])};

    for (auto corner: corners)
    {
        range.nearest = std::min(range.nearest, distanceTo(corner));
        range.farthest = std::max(range.farthest, distanceTo(corner));
    }

    if (!isRadial)
        return range;

    auto acrossFrom = [&](Canvas::Point from, Canvas::Point to)
    {
        return distanceFromCentre(
            {fromUnitCircle.tx + to.x - from.x, fromUnitCircle.ty + to.y - from.y});
    };

    auto diameter = std::max(acrossFrom(corners[0], corners[3]),
                             acrossFrom(corners[1], corners[2]));
    range.nearest = std::max(0.0, range.farthest - diameter);

    return range;
}

RepeatedGradient::Place RepeatedGradient::placeOf(double t) const
{
    auto period = std::floor(t);
    auto along = t - period;
    auto isBackwards = isReflected && std::fmod(period, 2.0) != 0.0;

    return {period, isBackwards ? 1.0 - along : along, isBackwards};
}

Canvas::GradientStop RepeatedGradient::colourAt(double t) const
{
    auto wanted = Canvas::GradientStop {.location = placeOf(t).along};
    auto after = std::lower_bound(stops.begin(), stops.end(), wanted, isEarlier);

    if (after == stops.begin())
        return stops.front();

    if (after == stops.end())
        return stops.back();

    return between(*(after - 1), *after, wanted.location);
}

double RepeatedGradient::nextBend(double t) const
{
    auto place = placeOf(t);
    auto here = Canvas::GradientStop {.location = place.along};

    if (place.isBackwards)
    {
        auto next = std::lower_bound(stops.begin(), stops.end(), here, isEarlier);

        return next == stops.begin() ? place.period + 1.0
                                     : place.period + 1.0 - (next - 1)->location;
    }

    auto next = std::upper_bound(stops.begin(), stops.end(), here, isEarlier);

    return next == stops.end() ? place.period + 1.0 : place.period + next->location;
}

// The canvas shows the colour at the middle of each cell of its gradient. Cells
// here are a pixel long and stay in place whatever the area; only those either
// side of a bend need a stop, as the colour between runs straight.
std::optional<CanvasGradient> RepeatedGradient::over(const Canvas::Rect& area) const
{
    auto isRadial = kind == Gradient::Kind::Radial;
    auto range = rangeOver(area);
    auto first = std::floor(range.nearest) - 1.0;
    auto last = std::floor(range.farthest) + 1.0;

    if (isRadial)
        first = std::max(first, 0.0);

    auto rampStart = isRadial ? 0.0 : first;
    auto cells = Canvas::GradientRamp::cellCountFor(last - rampStart + 1.0);

    if (isShorterThanAPixel() || cells > Canvas::largestGradientCells)
        return std::nullopt;

    auto result = CanvasGradient {};
    result.kind = kind;
    auto mostStops = mostStopsTimesCells / (last - first + 1.0);

    for (auto cell = first; cell <= last;)
    {
        auto t = (cell + 0.5 + originDistance) / periodLength;
        auto stop = colourAt(t);
        stop.location = (cell - rampStart + 0.5) / cells;
        result.stops.add(stop);

        if (result.stops.size() > mostStops)
            return std::nullopt;

        auto bend = nextBend(t) * periodLength - originDistance - 0.5;
        auto lastBeforeBend = std::min(std::ceil(bend) - 1.0, last);
        cell = std::max(lastBeforeBend, cell + 1.0);
    }

    auto length = cells * justUnderOne;

    if (isRadial)
    {
        result.radius = length / periodLength;
        result.toCanvas = fromUnitCircle;
        return result;
    }

    auto at = [&](double distance)
    { return Canvas::Point {direction.x * distance, direction.y * distance}; };

    result.start = at(rampStart);
    result.end = at(rampStart + length);
    return result;
}

Color RepeatedGradient::getAverageColour() const
{
    auto red = 0.0;
    auto green = 0.0;
    auto blue = 0.0;
    auto alpha = 0.0;

    auto addSpan = [&](const Canvas::GradientStop& a,
                       const Canvas::GradientStop& b,
                       double length)
    {
        auto meanInk = [&](double from, double to)
        {
            auto ends = 2.0 * (from * a.alpha + to * b.alpha);
            return (ends + from * b.alpha + to * a.alpha) / 6.0;
        };

        red += length * meanInk(a.red, b.red);
        green += length * meanInk(a.green, b.green);
        blue += length * meanInk(a.blue, b.blue);
        alpha += length * (a.alpha + b.alpha) * 0.5;
    };

    addSpan(stops.front(), stops.front(), stops.front().location);
    addSpan(stops.back(), stops.back(), 1.0 - stops.back().location);

    for (auto i = 1; i < stops.size(); ++i)
        addSpan(stops[i - 1], stops[i], stops[i].location - stops[i - 1].location);

    if (!(alpha > 0.0))
        return Color::black().withAlpha(0.f);

    return {(float) (red / alpha),
            (float) (green / alpha),
            (float) (blue / alpha),
            (float) alpha};
}
} // namespace eacp::UI
