#pragma once

#include "Rasterizer.h"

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
