#pragma once

#include "Clip.h"
#include "Color.h"
#include "Glyph.h"
#include "Gradient.h"
#include "Stroke.h"

#include <functional>

namespace eacp::Canvas
{
// An sRGB bitmap of premultiplied 8-bit RGBA, drawn the way a CGBitmapContext
// with kCGImageAlphaPremultipliedLast or kCGImageAlphaNoneSkipLast draws solid
// fills. Coordinates are pixels, y up from the bottom edge.
class ColorCanvas
{
public:
    ColorCanvas(int width,
                int height,
                BitmapAlpha alphaToUse = BitmapAlpha::premultiplied);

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

    // CGContextDrawLinearGradient, its points in user space mapped by `transform`.
    void drawLinearGradient(const Vector<GradientStop>& stops,
                            Point start,
                            Point end,
                            GradientExtent extent,
                            const Transform& transform = {});

    // CGContextDrawRadialGradient, its circles in user space mapped by
    // `transform`.
    void drawRadialGradient(const Vector<GradientStop>& stops,
                            Point startCentre,
                            double startRadius,
                            Point endCentre,
                            double endRadius,
                            GradientExtent extent,
                            const Transform& transform = {});

    // Intersects the clip with the path's coverage until the matching restore.
    void clip(const Path& path, FillRule rule = FillRule::nonZero);

    // Saves and restores the clip, colours, alpha and blend mode.
    void save();
    void restore();

    const ColorBitmap& getBitmap() const { return target; }

    // The clip's coverage of every pixel, 255 where nothing is clipped.
    Mask getClipCoverage() const;

    // The box a gradient's dither tile starts from: the pixels the clip touches,
    // some perhaps with no coverage.
    std::optional<PixelBox> getClipPixelBox() const;

    double getAlpha() const { return state.globalAlpha; }
    BlendMode getBlendMode() const { return state.mode; }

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

    // Paints the clip's coverage with the dithered colour `colourAt` gives each
    // pixel, nullopt where the gradient draws nothing; the dither tile starts at
    // `tileOrigin` (column, row from the top), and `tileColumn` maps a column
    // from there, in a row, to the tile's.
    void paintShading(
        const std::function<std::optional<Rgba16>(int x, int rowFromTop)>& colourAt,
        const std::function<int(int x, int rowFromTop)>& tileColumn,
        std::array<int, 2> tileOrigin,
        const Mask& clipCoverage);

    ColorBitmap target;
    BitmapAlpha bitmapAlpha = BitmapAlpha::premultiplied;
    State state;
    Vector<State> savedStates;
};
} // namespace eacp::Canvas
