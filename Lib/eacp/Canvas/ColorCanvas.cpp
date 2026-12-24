#include "ColorCanvas.h"

#include <cmath>

namespace eacp::Canvas
{
ColorCanvas::ColorCanvas(int width, int height, BitmapAlpha alphaToUse)
    : target(width, height)
    , bitmapAlpha(alphaToUse)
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

    auto coverage = getClipCoverage();
    auto box = getClipPixelBox();

    if (!box)
        return;

    auto plan = planLinearGradient(
        stops, start, end, extent, transform, *box, target.height);

    if (!plan)
        return;

    auto colourAt = [&](int x, int row) -> std::optional<Rgba16>
    {
        auto sample = plan->cells.at(x, row);

        if ((sample.place == Place::beforeStart && !extent.beforeStart)
            || (sample.place == Place::afterEnd && !extent.afterEnd))
            return std::nullopt;

        return plan->ramp.at(sample.cell);
    };

    auto tileColumn = [&](int x, int) { return plan->tileColumn(x); };
    paintShading(colourAt, tileColumn, plan->tileOrigin, coverage);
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

    auto coverage = getClipCoverage();
    auto box = getClipPixelBox();

    if (!box)
        return;

    auto plan = planRadialGradient(stops,
                                   startCentre,
                                   startRadius,
                                   endCentre,
                                   endRadius,
                                   extent,
                                   transform,
                                   *box,
                                   target.width,
                                   target.height);

    if (!plan)
        return;

    auto sampleAt = [&](int x, int row) -> std::optional<GradientSample>
    {
        if (!plan->cells.isEmpty())
            return plan->cells.at(x, row, extent);

        auto t = plan->field.at({x + 0.5, target.height - row - 0.5}, extent);

        if (!t)
            return std::nullopt;

        return sampleOf(*t, plan->ramp.getCellCount());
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

        return plan->ramp.at(sample.cell);
    };

    auto tileColumn = [&](int x, int row)
    { return plan->tileColumn(x, row, target.height); };

    paintShading(colourAt, tileColumn, plan->tileOrigin, coverage);
}

Mask ColorCanvas::getClipCoverage() const
{
    return state.clip.apply(Mask {target.width, target.height, 255});
}

std::optional<PixelBox> ColorCanvas::getClipPixelBox() const
{
    return state.clip.getPixelBox(target.width, target.height);
}

void ColorCanvas::paintShading(
    const std::function<std::optional<Rgba16>(int x, int rowFromTop)>& colourAt,
    const std::function<int(int x, int rowFromTop)>& tileColumn,
    std::array<int, 2> tileOrigin,
    const Mask& clipCoverage)
{
    auto alpha = (int) premultiply(1.0, 1.0, 1.0, state.globalAlpha).a;
    auto box = getClipPixelBox();

    if (!box)
        return;

    for (auto row = box->top; row < box->bottom; ++row)
        for (auto x = box->left; x < box->right; ++x)
        {
            auto covered = (int) clipCoverage.at(x, row);

            if (covered == 0)
                continue;

            auto colour = colourAt(x, row);

            if (!colour)
                continue;

            auto source = dither(
                *colour, tileColumn(x - tileOrigin[0], row), row - tileOrigin[1]);
            target.at(x, row) = blendShading(
                target.at(x, row), source, alpha, covered, state.mode, bitmapAlpha);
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
            target.pixels[i] =
                blend(target.pixels[i], source, value, state.mode, bitmapAlpha);
}
} // namespace eacp::Canvas
