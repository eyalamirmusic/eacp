#include "ColorCanvas.h"

#include <cmath>

namespace eacp::Canvas
{
namespace
{
// a x + b y + c >= 0.
struct HalfPlane
{
    double a = 0.0;
    double b = 0.0;
    double c = 0.0;

    double at(Point p) const { return a * p.x + b * p.y + c; }
};

Vector<Point> clipped(const Vector<Point>& polygon, const HalfPlane& plane)
{
    auto result = Vector<Point> {};

    for (auto i = 0; i < polygon.size(); ++i)
    {
        auto from = polygon[i];
        auto to = polygon[(i + 1) % polygon.size()];
        auto fromSide = plane.at(from);
        auto toSide = plane.at(to);

        if (fromSide >= 0.0)
            result.add(from);

        if ((fromSide >= 0.0) != (toSide >= 0.0))
        {
            auto weight = fromSide / (fromSide - toSide);
            result.add({from.x + (to.x - from.x) * weight,
                        from.y + (to.y - from.y) * weight});
        }
    }

    return result;
}

struct PixelBox
{
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
};

std::optional<PixelBox> coveredPixels(const Mask& coverage)
{
    auto box = PixelBox {coverage.width, coverage.height, 0, 0};

    for (auto row = 0; row < coverage.height; ++row)
        for (auto x = 0; x < coverage.width; ++x)
            if (coverage.at(x, row) != 0)
            {
                box.left = std::min(box.left, x);
                box.top = std::min(box.top, row);
                box.right = std::max(box.right, x + 1);
                box.bottom = std::max(box.bottom, row + 1);
            }

    if (box.right <= box.left)
        return std::nullopt;

    return box;
}

// The corners of a pixel box in the bitmap's coordinates, y upwards.
Vector<Point> cornersOf(const PixelBox& box, int height)
{
    auto top = (double) (height - box.top);
    auto bottom = (double) (height - box.bottom);
    return {{(double) box.left, bottom},
            {(double) box.right, bottom},
            {(double) box.right, top},
            {(double) box.left, top}};
}

// The top-left pixel of the box around the covered pixels and the band where
// the gradient draws.
std::optional<std::array<int, 2>>
    tileOrigin(const PixelBox& box, const Vector<HalfPlane>& band, int height)
{
    auto polygon = cornersOf(box, height);

    for (const auto& plane: band)
        polygon = clipped(polygon, plane);

    if (polygon.empty())
        return std::nullopt;

    auto left = polygon[0].x;
    auto highest = polygon[0].y;

    for (const auto& p: polygon)
    {
        left = std::min(left, p.x);
        highest = std::max(highest, p.y);
    }

    constexpr auto snap = 1.0 / (1 << 20);
    return std::array {(int) std::floor(left + snap),
                       height - (int) std::ceil(highest - snap)};
}

Vector<HalfPlane> boxAround(const Vector<Point>& shape)
{
    if (shape.empty())
        return {};

    auto low = shape[0];
    auto high = shape[0];

    for (const auto& p: shape)
    {
        low = {std::min(low.x, p.x), std::min(low.y, p.y)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y)};
    }

    return {{1.0, 0.0, -low.x},
            {-1.0, 0.0, high.x},
            {0.0, 1.0, -low.y},
            {0.0, -1.0, high.y}};
}

int columnOfConstantRows(int x)
{
    constexpr int stepWithinFour[] = {0, 1, 1, 2};
    return (x >> 2) + stepWithinFour[x & 3];
}
} // namespace

ColorCanvas::ColorCanvas(int width, int height)
    : target(width, height)
{
}

void ColorCanvas::setFillColor(double red, double green, double blue, double alpha)
{
    state.fill = {red, green, blue, alpha};
}

void ColorCanvas::setStrokeColor(double red, double green, double blue, double alpha)
{
    state.stroke = {red, green, blue, alpha};
}

void ColorCanvas::setAlpha(double alpha)
{
    state.globalAlpha = alpha;
}

void ColorCanvas::setBlendMode(BlendMode mode)
{
    state.mode = mode;
}

void ColorCanvas::fill(const Path& path, FillRule rule)
{
    paint(state.clip.fill(path, rule, target.width, target.height), state.fill);
}

void ColorCanvas::fillRect(const Rect& rect)
{
    paint(state.clip.fillRect(rect, target.width, target.height), state.fill);
}

void ColorCanvas::stroke(const Path& path,
                         const StrokeStyle& style,
                         const Transform& transform)
{
    auto device = deviceStroke(path, style, transform);

    if (!device)
        return;

    if (!device->thin)
    {
        paint(state.clip.fill(
                  device->outline, FillRule::nonZero, target.width, target.height),
              state.stroke);
        return;
    }

    paint(state.clip.apply(strokeCoverage(*device, target.width, target.height)),
          state.stroke);
}

void ColorCanvas::fillGlyph(const Path& outline, const GlyphStyle& style, Point pen)
{
    auto inked = style;
    inked.smoothingLevel =
        smoothingLevelOf(state.fill.red, state.fill.green, state.fill.blue);
    paint(state.clip.apply(
              rasterizeGlyph(outline, inked, pen, target.width, target.height)),
          state.fill);
}

void ColorCanvas::drawLinearGradient(const Vector<GradientStop>& stops,
                                     Point start,
                                     Point end,
                                     GradientExtent extent,
                                     const Transform& transform)
{
    using Place = GradientSample::Place;

    if (!isDrawable(stops))
        return;

    auto field = LinearField {start, end, transform};
    auto ramp = GradientRamp {stops, GradientRamp::cellCountFor(field.length())};
    auto cells = LinearGradientCells {field, ramp.getCellCount(), target.height};

    if (cells.isEmpty())
        return;

    auto coverage = state.clip.apply(Mask {target.width, target.height, 255});
    auto box = coveredPixels(coverage);

    if (!box)
        return;

    auto band = Vector<HalfPlane> {};

    if (!extent.beforeStart && !extent.afterEnd)
        band = boxAround(linearBoundingShape(
            start, end, transform, cornersOf(*box, target.height)));

    auto origin = tileOrigin(*box, band, target.height);

    if (!origin)
        return;

    auto colourAt = [&](int x, int row) -> std::optional<Rgba16>
    {
        auto sample = cells.at(x, row);

        if ((sample.place == Place::beforeStart && !extent.beforeStart)
            || (sample.place == Place::afterEnd && !extent.afterEnd))
            return std::nullopt;

        return ramp.at(sample.cell);
    };

    auto tileColumn = [&](int x, int)
    { return cells.isConstantAlongRows() ? columnOfConstantRows(x) : x; };

    paintShading(colourAt, tileColumn, *origin, coverage);
}

void ColorCanvas::drawRadialGradient(const Vector<GradientStop>& stops,
                                     Point startCentre,
                                     double startRadius,
                                     Point endCentre,
                                     double endRadius,
                                     GradientExtent extent,
                                     const Transform& transform)
{
    using Place = GradientSample::Place;

    auto field =
        RadialField {startCentre, startRadius, endCentre, endRadius, transform};

    if (field.isEmpty() || !isDrawable(stops))
        return;

    auto ramp = GradientRamp {stops, GradientRamp::cellCountFor(field.length())};
    auto coverage = state.clip.apply(Mask {target.width, target.height, 255});
    auto box = coveredPixels(coverage);

    if (!box)
        return;

    auto band = Vector<HalfPlane> {};

    if (!extent.beforeStart && !extent.afterEnd)
        band = boxAround(field.boundingShape(cornersOf(*box, target.height)));

    auto origin = tileOrigin(*box, band, target.height);

    if (!origin)
        return;

    auto cells = RadialGradientCells {
        field, ramp.getCellCount(), target.width, target.height};

    auto sampleAt = [&](int x, int row) -> std::optional<GradientSample>
    {
        if (!cells.isEmpty())
            return cells.at(x, row, extent);

        auto t = field.at({x + 0.5, target.height - row - 0.5}, extent);

        if (!t)
            return std::nullopt;

        return sampleOf(*t, ramp.getCellCount());
    };

    auto colourAt = [&](int x, int row) -> std::optional<Rgba16>
    {
        auto found = sampleAt(x, row);

        if (!found)
            return std::nullopt;

        auto sample = *found;

        if ((sample.place == Place::beforeStart && !extent.beforeStart)
            || (sample.place == Place::afterEnd && !extent.afterEnd))
            return std::nullopt;

        return ramp.at(sample.cell);
    };

    auto tileColumn = [&](int x, int row)
    {
        if (!field.growsFromItsCentre() || transform.b != 0.0)
            return x;

        if (field.isSinglePoint()
            || field.isRowPastEndCircle(target.height - row - 0.5))
            return columnOfConstantRows(x);

        return (x + 1) >> 1;
    };

    paintShading(colourAt, tileColumn, *origin, coverage);
}

void ColorCanvas::paintShading(
    const std::function<std::optional<Rgba16>(int x, int rowFromTop)>& colourAt,
    const std::function<int(int x, int rowFromTop)>& tileColumn,
    std::array<int, 2> tileOrigin,
    const Mask& clipCoverage)
{
    auto alpha = (int) premultiply(1.0, 1.0, 1.0, state.globalAlpha).a;

    for (auto row = 0; row < target.height; ++row)
        for (auto x = 0; x < target.width; ++x)
        {
            auto covered = (int) clipCoverage.at(x, row);

            if (covered == 0)
                continue;

            auto colour = colourAt(x, row);

            if (!colour)
                continue;

            auto source = dither(
                *colour, tileColumn(x - tileOrigin[0], row), row - tileOrigin[1]);
            target.at(x, row) =
                blendShading(target.at(x, row), source, alpha, covered, state.mode);
        }
}

void ColorCanvas::clip(const Path& path, FillRule rule)
{
    state.clip.intersect(path, rule, target.width, target.height);
}

void ColorCanvas::save()
{
    savedStates.add(state);
}

void ColorCanvas::restore()
{
    if (savedStates.empty())
        return;

    state = std::move(savedStates.back());
    savedStates.erase(savedStates.end() - 1, savedStates.end());
}

void ColorCanvas::paint(const Mask& coverage, const Ink& ink)
{
    auto source =
        premultiply(ink.red, ink.green, ink.blue, ink.alpha * state.globalAlpha);

    for (auto i = 0; i < target.pixels.size(); ++i)
        if (auto value = coverage.pixels[i]; value != 0)
            target.pixels[i] = blend(target.pixels[i], source, value, state.mode);
}
} // namespace eacp::Canvas
