#pragma once

#include "Clip.h"
#include "Color.h"
#include "Glyph.h"
#include "Stroke.h"

namespace eacp::Canvas
{
// An sRGB bitmap of premultiplied 8-bit RGBA, drawn the way a CGBitmapContext
// with kCGImageAlphaPremultipliedLast or kCGImageAlphaNoneSkipLast draws solid
// fills. Coordinates are pixels, y up from the bottom edge.
class ColorCanvas
{
public:
    ColorCanvas(int width, int height);

    // sRGB, straight alpha; each part clamped to 0 to 1.
    void setFillColor(double red, double green, double blue, double alpha = 1.0);
    void setStrokeColor(double red, double green, double blue, double alpha = 1.0);

    // CGContextSetAlpha: multiplies the fill and stroke colours' alpha.
    void setAlpha(double alpha);

    void setBlendMode(BlendMode mode);

    void fill(const Path& path, FillRule rule = FillRule::nonZero);
    void fillRect(const Rect& rect);

    // CGContextStrokePath in the stroke colour, with the path and style in user
    // space, mapped to the bitmap by `transform`.
    void stroke(const Path& path,
                const StrokeStyle& style,
                const Transform& transform = {});

    // CTFontDrawGlyphs of one glyph whose outline is `outline`, its pen at `pen`.
    // The smoothing level comes from the fill colour, not from `style`.
    void fillGlyph(const Path& outline, const GlyphStyle& style, Point pen);

    // Intersects the clip with the path's coverage until the matching restore.
    void clip(const Path& path, FillRule rule = FillRule::nonZero);

    // Saves and restores the clip, colours, alpha and blend mode.
    void save();
    void restore();

    const ColorBitmap& getBitmap() const { return target; }

private:
    struct Ink
    {
        double red = 0.0;
        double green = 0.0;
        double blue = 0.0;
        double alpha = 1.0;
    };

    struct State
    {
        ClipRegion clip;
        Ink fill;
        Ink stroke;
        double globalAlpha = 1.0;
        BlendMode mode = BlendMode::normal;
    };

    void paint(const Mask& coverage, const Ink& ink);

    ColorBitmap target;
    State state;
    Vector<State> savedStates;
};
} // namespace eacp::Canvas
