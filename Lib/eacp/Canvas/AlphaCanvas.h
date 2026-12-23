#pragma once

#include "Glyph.h"
#include "Rasterizer.h"
#include "Stroke.h"

#include <optional>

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

    // CGContextStrokePath with the path and style in user space, mapped to the
    // bitmap by `transform`.
    void stroke(const Path& path,
                const StrokeStyle& style,
                const Transform& transform = {});

    // CTFontDrawGlyphs of one glyph whose outline is `outline`, its pen at `pen`.
    void fillGlyph(const Path& outline, const GlyphStyle& style, Point pen);

    // Intersects the clip with the path's coverage until the matching restore.
    void clip(const Path& path, FillRule rule = FillRule::nonZero);

    void save();
    void restore();

    const Mask& getMask() const { return target; }

private:
    void paint(Mask coverage);

    Mask target;
    std::optional<Mask> clipMask;
    Vector<std::optional<Mask>> savedClips;
};
} // namespace eacp::Canvas
