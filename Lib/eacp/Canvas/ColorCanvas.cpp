#include "ColorCanvas.h"

namespace eacp::Canvas
{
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

    if (!device->contoursApart)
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
