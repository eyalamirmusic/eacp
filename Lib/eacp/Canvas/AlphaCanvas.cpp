#include "AlphaCanvas.h"

namespace eacp::Canvas
{
AlphaCanvas::AlphaCanvas(int width, int height)
    : target(width, height)
{
}

void AlphaCanvas::fill(const Path& path, FillRule rule)
{
    paint(clipRegion.fill(path, rule, {target.width, target.height}));
}

void AlphaCanvas::fillRect(const Rect& rect)
{
    paint(clipRegion.fillRect(rect, {target.width, target.height}));
}

void AlphaCanvas::stroke(const Path& path,
                         const StrokeStyle& style,
                         const Transform& transform)
{
    auto device = deviceStroke(path, style, transform);

    if (!device)
        return;

    if (!device->thin)
    {
        paint(clipRegion.fill(
            device->outline, FillRule::nonZero, {target.width, target.height}));
        return;
    }

    paint(clipRegion.apply(strokeCoverage(*device, target.width, target.height),
                           {target.width, target.height}));
}

void AlphaCanvas::fillGlyph(const Path& outline, const GlyphStyle& style, Point pen)
{
    paint(clipRegion.apply(
        rasterizeGlyph(outline, style, pen, target.width, target.height),
        {target.width, target.height}));
}

void AlphaCanvas::clip(const Path& path, FillRule rule)
{
    clipRegion.intersect(path, rule, {target.width, target.height});
}

void AlphaCanvas::save()
{
    savedClips.add(clipRegion);
}

void AlphaCanvas::restore()
{
    if (savedClips.empty())
        return;

    clipRegion = std::move(savedClips.back());
    savedClips.erase(savedClips.end() - 1, savedClips.end());
}

void AlphaCanvas::paint(const Mask& coverage)
{
    compositeOver(target, coverage);
}
} // namespace eacp::Canvas
