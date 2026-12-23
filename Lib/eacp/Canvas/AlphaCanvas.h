#pragma once

#include "Clip.h"
#include "Glyph.h"

namespace eacp::Canvas
{
// An alpha-only bitmap drawn in opaque coverage, the way a CGBitmapContext with
// kCGImageAlphaOnly draws a fill colour of alpha 1. Coordinates are pixels,
// y up from the bottom edge.
class AlphaCanvas
{
public:
    AlphaCanvas(int width, int height);

    void fill(const Path& path, FillRule rule = FillRule::nonZero);
    void fillRect(const Rect& rect);

    // CTFontDrawGlyphs of one glyph whose outline is `outline`, its pen at `pen`.
    void fillGlyph(const Path& outline, const GlyphStyle& style, Point pen);

    // Intersects the clip with the path's coverage until the matching restore.
    void clip(const Path& path, FillRule rule = FillRule::nonZero);

    void save();
    void restore();

    const Mask& getMask() const { return target; }

private:
    Mask target;
    ClipRegion clipRegion;
    Vector<ClipRegion> savedClips;
};
} // namespace eacp::Canvas
