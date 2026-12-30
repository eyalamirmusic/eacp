#pragma once

#include "../Common.h"
#include "../Render/DrawList.h"
#include "../Render/GradientRamps.h"
#include "../Render/PathShape.h"
#include "BlendMode.h"

#include <eacp/GPUWidgets/Path/AffineTransform.h>

#include <string_view>

namespace eacp::UI
{
class CanvasPainter;

enum class Justification
{
    Left,
    Centred,
    Right
};

// The painter handed to Component::paint, recording into a DrawList in logical
// points of the calling component's space; see the README's "Painting".
class Graphics
{
public:
    // `bounds` is the painted area in its own space, where the clip starts.
    // With a canvas, drawing goes there and nothing is recorded.
    Graphics(DrawList& listToUse,
             GradientRamps& rampsToUse,
             Text::TextRenderer& textToUse,
             const Rect& bounds,
             CanvasPainter* canvasToUse = nullptr);

    void setColour(const Color& colour);
    Color getColour() const;

    // Until changed or restoreState, for a component painted on a canvas; see the
    // README's "Painting on a canvas". Elsewhere any mode but normal is logged
    // once and drawing stays normal.
    void setBlendMode(BlendMode mode);

    // Every call after this, text and images included, casts a shadow in `colour`
    // until clearShadow or restoreState. `drawShadow` draws one box's alone. For a
    // component painted on a canvas; elsewhere logged once, and nothing casts one.
    void setShadow(const Color& colour, Point offset, float blur = 0.f);
    void clearShadow();

    // Every fill after this takes the gradient until clearGradient or
    // restoreState. Its geometry is read in the space in force at this call.
    void setGradient(const Gradient& gradient);
    void clearGradient();
    bool hasGradient() const;

    // Fills the whole clip region, whatever the current origin.
    void fillAll();
    void fillAll(const Color& colour);

    void fillRect(const Rect& rect);

    void fillRoundedRect(const Rect& rect, float cornerRadius);

    // Radii that do not fit shrink together, as fittedRadii does.
    void fillRoundedRect(const Rect& rect, const CornerRadii& radii);

    // An outline drawn inside the rect's edges.
    void drawRect(const Rect& rect, float thickness = 1.f);

    void drawRect(const Rect& rect, const BorderWidths& widths);

    void
        drawRoundedRect(const Rect& rect, float cornerRadius, float thickness = 1.f);

    void drawRoundedRect(const Rect& rect,
                         const CornerRadii& radii,
                         float thickness = 1.f);

    // CSS's border, in one colour: inner corners are ellipses, square where a
    // side swallows the radius.
    void drawRoundedRect(const Rect& rect,
                         const CornerRadii& radii,
                         const BorderWidths& widths);

    void drawLine(Point a, Point b, float thickness = 1.f);

    // One box's shadow, in the current colour, never over the box itself. For
    // whatever is drawn to cast one, see setShadow.
    void drawShadow(const ShadowShape& shadow);

    // In the current colour.
    void fillPath(const PathShape& shape);

    // The layer's content as a unit, faded by its opacity and cut by the clip.
    void drawLayer(const Layer& layer);

    // In the image's own colours, through the clip in force.
    void drawImage(const ImageRef& image, const Rect& dest, float opacity = 1.f);

    // `source` is in the image's own pixels.
    void drawImage(const ImageRef& image,
                   const Rect& source,
                   const Rect& dest,
                   float opacity = 1.f);

    // Cut to `corners`, in the current space, inside whatever clip is in force.
    void drawImage(const ImageRef& image,
                   const Rect& source,
                   const Rect& dest,
                   const RoundedRect& corners,
                   float opacity = 1.f);

    void drawImage(const ImageRef& image, const Rect& dest, const ImageStyle& style);

    void drawImage(const ImageRef& image,
                   const Rect& source,
                   const Rect& dest,
                   const ImageStyle& style);

    void drawImage(const ImageRef& image,
                   const Rect& source,
                   const Rect& dest,
                   const RoundedRect& corners,
                   const ImageStyle& style);

    // Returns the advance, to chain runs along a line.
    float drawText(std::string_view text, Point baselineLeft);

    // Vertically centred on `area`.
    void drawText(std::string_view text,
                  const Rect& area,
                  Justification justification = Justification::Left);

    float measureText(std::string_view text) const;
    float lineHeight() const;
    float ascent() const;

    // Positive, without the line gap lineHeight() - ascent() includes.
    float descent() const;

    // In points; the three sum to lineHeight().
    FontMetrics fontMetrics() const;

    // Stacked with the rest of the state; measurement follows it, letterSpacing
    // included.
    void setFont(const Font& font);

    void setFontSize(float pointSize);
    void setFontStyle(FontStyle style);

    // Extra points between characters, none after the last.
    void setLetterSpacing(float spacing);

    const Font& getFont() const;

    void translate(float x, float y);

    // Everything after this is drawn through `transform`, in the current space,
    // until restoreState; one with no inverse or not finite draws nothing. For a
    // component painted on a canvas; elsewhere only a translation applies, and any
    // other is logged once and ignored. See the README's "Painting on a canvas".
    void addTransform(const GPUWidgets::AffineTransform& transform);

    // A positive angle turns x towards y, clockwise on screen.
    void rotate(float radians, Point centre = {});
    void scale(float x, float y);

    // In the current space. Only ever narrows.
    void reduceClipRegion(const Rect& rect);

    // At most two rounded clips cut at once; a third narrows to its rect only.
    void reduceClipRegion(const Rect& rect, const CornerRadii& radii);

    // Everything drawn after this lands over everything before it, text
    // included, at the cost of one batch break.
    void paintOver();

    // Until restoreState. Needs a mask-backed shape: a meshed one, one the atlas
    // refused, or a third nested shaped clip narrows to its bounds only. On a
    // canvas every shape cuts, and an empty one cuts everything.
    void reduceClipToShape(const PathShape& shape);

    bool hasClipShape() const;

    // In the current space: the smallest box around the rectangles clipped to, and
    // around the bounds of any other shape.
    Rect getClipBounds() const;

    // Only this painting's own clip: ancestors' clips apply at replay.
    bool isClipEmpty() const;

    void saveState();
    void restoreState();

    struct ScopedState
    {
        explicit ScopedState(Graphics& graphicsToUse);
        ~ScopedState();

        ScopedState(const ScopedState&) = delete;
        ScopedState& operator=(const ScopedState&) = delete;

        Graphics& graphics;
    };

    // Draws what follows, until endTransparencyLayer, as one image in the blend
    // mode in force; see the README's "Painting on a canvas". Elsewhere logged once,
    // and only the state and `bounds`' clip apply.
    void beginTransparencyLayer(float opacity = 1.f);

    // Cut to `bounds`, in the current space, grown to whole pixels.
    void beginTransparencyLayer(const Rect& bounds, float opacity = 1.f);

    // Restores the state, dropping any saved since the layer began.
    void endTransparencyLayer();

    struct ScopedTransparencyLayer
    {
        explicit ScopedTransparencyLayer(Graphics& graphicsToUse,
                                         float opacity = 1.f);
        ScopedTransparencyLayer(Graphics& graphicsToUse,
                                const Rect& bounds,
                                float opacity = 1.f);
        ~ScopedTransparencyLayer();

        ScopedTransparencyLayer(const ScopedTransparencyLayer&) = delete;
        ScopedTransparencyLayer& operator=(const ScopedTransparencyLayer&) = delete;

        Graphics& graphics;
    };

private:
    struct State
    {
        Color colour = Color::white();
        GradientFill gradient;
        Font font;

        Point origin;

        // Without the clips made under a transform, which the canvas keeps.
        Rect clip;
        ClipMask clipMask;
    };

    Rect toLocal(const Rect& rect) const;
    Point toLocal(Point point) const;

    bool isTransformed() const;
    bool hasTransformedClip() const;

    void recordClip();

    void setCanvasGradient(const Gradient& gradient);

    // In a state saved for the layer.
    void openTransparencyLayer(float opacity);

    // As the other, but cut to `bounds` inside the layer, whose shadow lands
    // outside them.
    void openShadowedTransparencyLayer(const Rect& bounds, float opacity);
    void popState();

    DrawList& list;
    GradientRamps& ramps;
    Text::TextRenderer& text;
    CanvasPainter* canvas = nullptr;

    State state;
    Vector<State> stack;

    // The size of `stack` as each open transparency layer began.
    Vector<int> layerStarts;

    Rect recordedClip;
    ClipMask recordedClipMask;
};
} // namespace eacp::UI
