#include "AlphaCanvas.h"

namespace eacp::Canvas
{
AlphaCanvas::AlphaCanvas(int width, int height)
    : target(width, height)
{
}

void AlphaCanvas::fill(const Path& path, FillRule rule)
{
    compositeOver(target, clipRegion.fill(path, rule, target.width, target.height));
}

void AlphaCanvas::fillRect(const Rect& rect)
{
    compositeOver(target, clipRegion.fillRect(rect, target.width, target.height));
}

void AlphaCanvas::fillGlyph(const Path& outline, const GlyphStyle& style, Point pen)
{
    compositeOver(target,
                  clipRegion.apply(rasterizeGlyph(
                      outline, style, pen, target.width, target.height)));
}

void AlphaCanvas::clip(const Path& path, FillRule rule)
{
    clipRegion.intersect(path, rule, target.width, target.height);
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
} // namespace eacp::Canvas
