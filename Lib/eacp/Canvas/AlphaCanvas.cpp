#include "AlphaCanvas.h"

namespace eacp::Canvas
{
AlphaCanvas::AlphaCanvas(int width, int height)
    : target(width, height)
{
}

void AlphaCanvas::fill(const Path& path, FillRule rule)
{
    paint(rasterize(path, rule, target.width, target.height));
}

void AlphaCanvas::fillRect(const Rect& rect)
{
    paint(rasterizeFillRect(rect, target.width, target.height));
}

void AlphaCanvas::stroke(const Path& path,
                         const StrokeStyle& style,
                         const Transform& transform)
{
    auto device = deviceStroke(path, style, transform);

    if (!device)
        return;

    paint(strokeCoverage(*device, target.width, target.height));
}

void AlphaCanvas::fillGlyph(const Path& outline, const GlyphStyle& style, Point pen)
{
    paint(rasterizeGlyph(outline, style, pen, target.width, target.height));
}

void AlphaCanvas::clip(const Path& path, FillRule rule)
{
    auto coverage = rasterize(path, rule, target.width, target.height);

    if (clipMask)
        multiply(*clipMask, coverage);
    else
        clipMask = std::move(coverage);
}

void AlphaCanvas::save()
{
    savedClips.add(clipMask);
}

void AlphaCanvas::restore()
{
    if (savedClips.empty())
        return;

    clipMask = std::move(savedClips.back());
    savedClips.erase(savedClips.end() - 1, savedClips.end());
}

void AlphaCanvas::paint(Mask coverage)
{
    if (clipMask)
        multiply(coverage, *clipMask);

    compositeOver(target, coverage);
}
} // namespace eacp::Canvas
