#include "ColorCanvas.h"

#include <algorithm>
#include <cmath>

namespace eacp::Canvas
{
namespace
{
PixelBox intersectBoxes(const PixelBox& a, const PixelBox& b)
{
    auto box = PixelBox {std::max(a.left, b.left),
                         std::max(a.top, b.top),
                         std::min(a.right, b.right),
                         std::min(a.bottom, b.bottom)};

    if (box.left >= box.right || box.top >= box.bottom)
        return {};

    return box;
}

// The rect grown to whole pixels, its part in the bitmap.
PixelBox wholePixelsOf(const Rect& rect, int width, int height)
{
    auto within = [](double position, int size)
    { return position > 0.0 ? (int) std::min(position, (double) size) : 0; };
    auto column = [&](double x) { return within(x, width); };
    auto row = [&](double y) { return height - within(y, height); };

    auto oppositeX = rect.x + rect.width;
    auto oppositeY = rect.y + rect.height;

    return {column(std::floor(std::min(rect.x, oppositeX))),
            row(std::ceil(std::max(rect.y, oppositeY))),
            column(std::ceil(std::max(rect.x, oppositeX))),
            row(std::floor(std::min(rect.y, oppositeY)))};
}

int alphaByteOf(double alpha)
{
    return premultiply(1.0, 1.0, 1.0, alpha).a;
}
} // namespace

ColorCanvas::Surface::Surface(const PixelBox& boxToUse, BitmapAlpha alphaToUse)
    : box(boxToUse)
    , bitmap(boxToUse.right - boxToUse.left, boxToUse.bottom - boxToUse.top)
    , alpha(alphaToUse)
{
}

Rgba8& ColorCanvas::Surface::at(int x, int rowFromTop)
{
    return bitmap.at(x - box.left, rowFromTop - box.top);
}

ColorCanvas::ColorCanvas(int widthToUse, int heightToUse, BitmapAlpha alphaToUse)
    : width(widthToUse)
    , height(heightToUse)
    , base({0, 0, widthToUse, heightToUse}, alphaToUse)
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
    paint(state.clip.fill(path, rule, getPlace()), state.fill);
}

void ColorCanvas::fillRect(const Rect& rect)
{
    paint(state.clip.fillRect(rect, width, height), state.fill);
}

void ColorCanvas::stroke(const Path& path,
                         const StrokeStyle& style,
                         const Transform& transform)
{
    auto place = getPlace();
    auto device = deviceStroke(path, style, transform);

    if (!device || place.isEmpty())
        return;

    if (!device->thin)
    {
        paint(state.clip.fill(device->outline, FillRule::nonZero, place),
              state.stroke);
        return;
    }

    if (!place.isWholeCanvas())
        device = deviceStroke(path, style, place.toBitmap().after(transform));

    paint(state.clip.apply(place.onCanvas(
              strokeCoverage(*device, place.width(), place.height()))),
          state.stroke);
}

void ColorCanvas::fillGlyph(const Path& outline, const GlyphStyle& style, Point pen)
{
    auto inked = style;
    inked.smoothingLevel =
        smoothingLevelOf(state.fill.red, state.fill.green, state.fill.blue);
    auto place = getPlace();

    if (place.isEmpty())
        return;

    auto coverage = rasterizeGlyph(
        outline, inked, place.toBitmap().apply(pen), place.width(), place.height());
    paint(state.clip.apply(place.onCanvas(std::move(coverage))), state.fill);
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

    auto place = getPlace();
    auto plan = planLinearGradient(stops,
                                   start,
                                   end,
                                   extent,
                                   place.toBitmap().after(transform),
                                   place.toBitmap(*box),
                                   place.height());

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

    auto place = getPlace();
    auto plan = planRadialGradient(stops,
                                   startCentre,
                                   startRadius,
                                   endCentre,
                                   endRadius,
                                   extent,
                                   place.toBitmap().after(transform),
                                   place.toBitmap(*box),
                                   place.width(),
                                   place.height());

    if (!plan)
        return;

    auto sampleAt = [&](int x, int row) -> std::optional<GradientSample>
    {
        if (!plan->cells.isEmpty())
            return plan->cells.at(x, row, extent);

        auto t = plan->field.at({x + 0.5, place.height() - row - 0.5}, extent);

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
    { return plan->tileColumn(x, row, place.height()); };

    paintShading(colourAt, tileColumn, plan->tileOrigin, coverage);
}

Mask ColorCanvas::getClipCoverage() const
{
    return state.clip.apply(Mask {width, height, 255});
}

std::optional<PixelBox> ColorCanvas::getClipPixelBox() const
{
    return state.clip.getPixelBox(getPlace());
}

void ColorCanvas::paintShading(
    const std::function<std::optional<Rgba16>(int x, int rowFromTop)>& colourAt,
    const std::function<int(int x, int rowFromTop)>& tileColumn,
    std::array<int, 2> tileOrigin,
    const Mask& clipCoverage)
{
    auto alpha = alphaByteOf(state.globalAlpha);
    auto& target = getTarget();
    auto clipBox = getClipPixelBox();

    if (!clipBox)
        return;

    auto box = getPlace().toBitmap(*clipBox);

    for (auto row = box.top; row < box.bottom; ++row)
        for (auto x = box.left; x < box.right; ++x)
        {
            auto covered =
                (int) clipCoverage.at(target.box.left + x, target.box.top + row);

            if (covered == 0)
                continue;

            auto colour = colourAt(x, row);

            if (!colour)
                continue;

            auto source = dither(
                *colour, tileColumn(x - tileOrigin[0], row), row - tileOrigin[1]);
            auto& pixel = target.bitmap.at(x, row);
            pixel = blendShading(
                pixel, source, alpha, covered, state.mode, target.alpha);
        }
}

void ColorCanvas::clip(const Path& path, FillRule rule)
{
    state.clip.intersect(path, rule, getPlace());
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

    auto& target = getTarget();

    for (auto row = target.box.top; row < target.box.bottom; ++row)
        for (auto x = target.box.left; x < target.box.right; ++x)
            if (auto value = coverage.at(x, row); value != 0)
            {
                auto& pixel = target.at(x, row);
                pixel = blend(pixel, source, value, state.mode, target.alpha);
            }
}

ColorCanvas::Surface& ColorCanvas::getTarget()
{
    return layers.empty() ? base : layers.back();
}

BitmapPlace ColorCanvas::getPlace() const
{
    return {layers.empty() ? base.box : layers.back().box, width, height};
}

void ColorCanvas::beginLayer()
{
    openLayer({0, 0, width, height});
}

void ColorCanvas::beginLayer(const Rect& rect)
{
    openLayer(wholePixelsOf(rect, width, height));
}

void ColorCanvas::openLayer(const PixelBox& area)
{
    auto box = intersectBoxes(getClipPixelBox().value_or(PixelBox {}), area);

    save();
    state.globalAlpha = 1.0;
    state.mode = BlendMode::normal;
    state.clip = {};
    layers.add(Surface {box, BitmapAlpha::premultiplied});
}

void ColorCanvas::endLayer()
{
    restore();

    if (layers.empty())
        return;

    auto layer = std::move(layers.back());
    layers.erase(layers.end() - 1, layers.end());
    paintLayer(layer);
}

void ColorCanvas::paintLayer(Surface& layer)
{
    auto& target = getTarget();
    auto box = intersectBoxes(layer.box, target.box);
    auto coverage = getClipCoverage();
    auto edges = state.clip.getEdgesWithin(box);
    auto isFaded = (float) state.globalAlpha < 1.0f;
    auto alpha = alphaByteOf(state.globalAlpha);

    for (auto row = box.top; row < box.bottom; ++row)
        for (auto x = box.left; x < box.right; ++x)
        {
            auto covered = (int) coverage.at(x, row);

            if (covered == 0)
                continue;

            auto source = layer.at(x, row);
            auto& pixel = target.at(x, row);
            pixel =
                isFaded
                    ? blendShading(
                          pixel, source, alpha, covered, state.mode, target.alpha)
                    : blendLayer(
                          pixel, source, covered, edges, state.mode, target.alpha);
        }
}
} // namespace eacp::Canvas
