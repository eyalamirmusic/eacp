#include "ColorCanvas.h"

namespace eacp::Canvas
{
ColorCanvas::ColorCanvas(int width, int height)
    : target(width, height)
{
}

void ColorCanvas::setFillColor(double red, double green, double blue, double alpha)
{
    state.red = red;
    state.green = green;
    state.blue = blue;
    state.alpha = alpha;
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
    paint(state.clip.fill(path, rule, target.width, target.height));
}

void ColorCanvas::fillRect(const Rect& rect)
{
    paint(state.clip.fillRect(rect, target.width, target.height));
}

void ColorCanvas::fillGlyph(const Path& outline, const GlyphStyle& style, Point pen)
{
    auto inked = style;
    inked.smoothingLevel = smoothingLevelOf(state.red, state.green, state.blue);
    paint(state.clip.apply(
        rasterizeGlyph(outline, inked, pen, target.width, target.height)));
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

void ColorCanvas::paint(const Mask& coverage)
{
    auto source = premultiply(
        state.red, state.green, state.blue, state.alpha * state.globalAlpha);

    for (auto i = 0; i < target.pixels.size(); ++i)
        if (auto value = coverage.pixels[i]; value != 0)
            target.pixels[i] = blend(target.pixels[i], source, value, state.mode);
}
} // namespace eacp::Canvas
