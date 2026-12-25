#pragma once

#include "Clip.h"
#include "Color.h"
#include "Glyph.h"
#include "Gradient.h"
#include "Image.h"
#include "Shadow.h"
#include "Stroke.h"
#include "TransformedImage.h"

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

    // sRGB, straight alpha; each part clamped to 0 to 1, NaN taken as 0.
    void setFillColor(double red, double green, double blue, double alpha = 1.0);
    void setStrokeColor(double red, double green, double blue, double alpha = 1.0);

    // CGContextSetAlpha: multiplies the fill and stroke colours' alpha. Clamped
    // to 0 to 1, NaN taken as 0.
    void setAlpha(double alpha);

    void setBlendMode(BlendMode mode);

    // CGContextSetShadowWithColor: everything drawn casts a shadow until clearShadow
    // or restore, a layer as one image. The offset, y up, and the blur are in
    // pixels, whatever the transform. The colour is clamped as setFillColor's is.
    void setShadow(Point offset,
                   double blur,
                   double red,
                   double green,
                   double blue,
                   double alpha = 1.0);
    void clearShadow();
    bool hasShadow() const { return state.shadow.has_value(); }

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

    // CGContextSetInterpolationQuality, for drawImage.
    void setInterpolation(Interpolation quality);

    // CGContextDrawImage, the image's first row at the top of `destination`, which is
    // in user space, mapped by `transform`. Returns false with nothing drawn for an
    // image or destination without a positive finite size and for a transform without
    // an inverse.
    [[nodiscard]] bool drawImage(const ImageView& image,
                                 const Rect& destination,
                                 const Transform& transform = {});

    // Intersects the clip with the path's coverage until the matching restore.
    void clip(const Path& path, FillRule rule = FillRule::nonZero);

    // Saves and restores the clip, colours, alpha, blend mode, shadow and
    // interpolation.
    void save();
    void restore();

    // CGContextBeginTransparencyLayer: saves the state, then draws into a clear
    // layer with an alpha of 1, normal blending and no shadow until endLayer. The
    // layer covers the clip's pixels, within `rect` grown to whole pixels when
    // given, each as much larger as the shadow in force reaches.
    void beginLayer();
    void beginLayer(const Rect& rect);

    // CGContextEndTransparencyLayer: restores the state, then draws the layer's
    // shadow and the layer through its clip, alpha and blend mode. With no layer
    // open it only restores.
    void endLayer();

    // The bitmap without the layers still open.
    const ColorBitmap& getBitmap() const { return base.bitmap; }

    // The clip's coverage of every pixel, 255 where nothing is clipped.
    Mask getClipCoverage() const;

    // The box a gradient's dither tile starts from: the pixels of the bitmap, or of
    // the open layer, that the clip touches, some perhaps with no coverage.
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
        std::optional<Shadow> shadow;
        Interpolation interpolation = Interpolation::standard;
    };

    struct Shape
    {
        // Its coverage of any bitmap, before the clip.
        std::function<ShapeCoverage(const BitmapPlace&)> within;

        // Its coverage of the canvas through the clip, whose pixel box is given
        // when the shape has a shadow, moved by whole pixels.
        std::function<Mask(const std::optional<PixelBox>& shadowedClip,
                           const ShadowShift& shift)>
            clipped;

        // In clear mode a fill's own alpha cannot make its shadow too faint to cast.
        bool isFill = false;
    };

    // A bitmap holding the pixels of `box` in the canvas.
    struct Surface
    {
        Surface(const PixelBox& boxToUse,
                const PixelBox& frameToUse,
                BitmapAlpha alphaToUse);

        Rgba8& at(int x, int rowFromTop);

        PixelBox box;

        // The pixels the masks painted on it cover, the canvas's among them.
        PixelBox frame;
        ColorBitmap bitmap;
        BitmapAlpha alpha;
    };

    // The innermost open layer, or the base bitmap.
    Surface& getTarget();
    BitmapPlace getPlace() const;

    // Whether a shadow is set, with an alpha of at least 1/255.
    bool castsShadow() const;

    // The clip's pixels, and those that cast a shadow on them.
    PixelBox getLayerArea() const;
    void openLayer(const PixelBox& box);
    void castLayerShadow(const Surface& layer);
    void paintLayer(Surface& layer);

    Mask getClipCoverageOf(const BitmapPlace& place) const;

    // Paints the shadow of an image whose alpha in the pixels of `casterBox` is
    // `caster`.
    void castImageShadow(const Mask& caster, const PixelBox& casterBox);

    // Paints the shadow of an image drawn over `rect`, in canvas pixels, y up.
    void castUprightImageShadow(const ImageView& image, const Rect& rect);

    // The same for one drawn over `rect` under a transform that is not upright.
    void castTransformedImageShadow(const ImageView& image,
                                    const Rect& rect,
                                    const Transform& transform);

    void draw(const Shape& shape, const Ink& ink);
    void drawWithShadow(const Shape& shape, const Ink& ink, const Shadow& shadow);
    void paint(const Mask& coverage, const Ink& ink);

    // A gradient's colours in the target's own pixels, nullopt where it draws
    // nothing. The dither tile starts at `tileOrigin` (column, row from the top),
    // which may be outside the target, and `tileColumn` maps a column counted from
    // the first one drawn, in a row, to the tile's.
    struct Shading
    {
        // For a pixel of a box whose first column is `leftOfBox`.
        std::optional<Rgba8> at(int x, int rowFromTop, int leftOfBox) const;

        std::function<std::optional<Rgba16>(int x, int rowFromTop)> colourAt;
        std::function<int(int x, int rowFromTop)> tileColumn;
        std::array<int, 2> tileOrigin;
    };

    // Composites what an ImageSampler or TransformedImageSampler of the target's
    // bitmap gives through the clip.
    template <typename Sampler>
    void paintImage(Sampler& sampler, bool isWhole, bool isReducedToPixels);

    // The pixels a gradient is laid out over: the clip's, and those that would cast
    // a shadow on them.
    std::optional<PixelBox> getShadingBox() const;
    void paintShading(const Shading& shading, const PixelBox& shadingBox);

    int width = 0;
    int height = 0;
    Surface base;
    Vector<Surface> layers;
    State state;
    Vector<State> savedStates;
};
} // namespace eacp::Canvas
