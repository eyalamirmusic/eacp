#pragma once

#include "../Render/Gradient.h"
#include "../Render/ImageTexture.h"
#include "../Render/Layer.h"
#include "../Render/PathShape.h"
#include "BlendMode.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/GPU/Frame/Frame.h>
#include <eacp/Text/TextRenderer.h>

#include <memory>
#include <optional>
#include <string_view>

namespace eacp::UI
{
struct CanvasGradient;
struct ShadowShape;

// The GPU canvas behind a component's paint() and the layer that shows it.
// Shapes are in the component's points.
class CanvasPainter
{
public:
    explicit CanvasPainter(Component& owner);
    ~CanvasPainter();

    // In fractions of a device pixel. Returns whether it changed, which leaves
    // what the canvas holds out of place.
    bool setPixelPhase(Point newPhase);

    // Starts from a clear canvas. Within a frame, both calls and the drawing
    // between them belong inside one Frame::Pause.
    void begin(const Rect& bounds, float scaleToUse, Text::GlyphEngine engine);
    void end();

    // Whether a layer drawn since begin() has changed.
    bool isOutdated() const { return outdated; }

    void drawnLayerChanged();
    void drawnLayerDeleted(const Layer& deleted);

    bool needsShowing() const;

    // With no pass open.
    void showIn(GPU::Frame& frame);

    void dropCanvas();

    const Layer& getLayer() const { return layer; }

    void fillRect(const Rect& rect, const Color& colour);
    void fillRoundedRect(const RoundedRect& shape, const Color& colour);
    void drawBorder(const RoundedRect& shape,
                    const BorderWidths& widths,
                    const Color& colour);
    void drawLine(Point a, Point b, float thickness, const Color& colour);

    // Casts nothing itself, whatever the shadow in force.
    void drawShadow(const ShadowShape& shadow, const Color& colour);

    // The shape's path, or its stroke's outline, whether or not it has a mask.
    void fillPath(const PathShape& shape, Point origin, const Color& colour);

    // In the colour, whatever the gradient. Returns the advance.
    float drawText(Text::TextRenderer& text,
                   std::string_view textToDraw,
                   Point baselineLeft,
                   const Font& font,
                   const Color& colour);

    // `source` in texels. Rounded corners cut it.
    void drawImage(const ImageRef& image,
                   const Rect& source,
                   const Rect& destination,
                   const RoundedRect& corners,
                   const ImageStyle& style);

    // As the texture holds it now. One that is rotated, sheared or mirrored is
    // refused.
    void drawLayer(const Layer& drawn, const Rect& destination);

    void setBlendMode(BlendMode mode);

    // Every call after this casts one, until clearShadow or restoreState. Not
    // finite, transparent or too far to cast, it is none.
    void setShadow(const Color& colour, Point offset, float blur);
    void clearShadow();
    bool hasShadow() const;

    // Every fill after this takes the gradient in place of its colour, until
    // clearGradient or restoreState. `origin` places it.
    void setGradient(const Gradient& gradient, Point origin);
    void clearGradient();

    // Snapped out to whole pixels.
    void reduceClip(const Rect& rect);
    void reduceClip(const RoundedRect& shape);
    void reduceClip(const PathShape& shape, Point origin);

    // In the shape's points, snapped out to whole pixels once at `origin` and cut
    // to about the canvas; empty for a shape with nothing to draw.
    Rect getPixelBounds(const PathShape& shape, Point origin) const;

    void saveState();
    void restoreState();

    // Between a saveState and its restoreState, which end() adds to a layer left
    // open. `opacity` is from 0 to 1.
    void beginTransparencyLayer(float opacity);

    // Cut to `bounds`, and its shadow only to the clip in force.
    void beginTransparencyLayer(const Rect& bounds, float opacity);
    void endTransparencyLayer();

    // Logs each call once per component.
    void reportUnsupported(std::string_view call);

private:
    void forgetDrawnLayers();

    bool ensureCanvas();
    void clear();

    void fill(const Canvas::Path& canvasPath,
              const Color& colour,
              Canvas::FillRule rule = Canvas::FillRule::evenOdd);

    struct PlacedGradient;

    struct State
    {
        std::shared_ptr<const PlacedGradient> gradient;
        BlendMode blendMode = BlendMode::normal;

        // In pixels, how far off the canvas a shape can cast onto it: by the
        // shadow in force, and by those of the open transparency layers.
        double shadowReach = 0.0;
        double layersReach = 0.0;
    };

    // Several canvas operations that cast one shadow, all within `area`. With no
    // shadow in force it does nothing.
    struct ShadowGroup;

    void openTransparencyLayer(float opacity);

    // The canvas and what can cast a shadow on it.
    Canvas::Rect getDrawnArea() const;

    // In pixels. Logs `call` once per component where it cannot.
    bool canCastOver(double reach, std::string_view call);

    bool isDrawable(const CanvasGradient& gradient) const;

    // The part of the drawn area a path can cover.
    Canvas::Rect getReach(const Canvas::Path& canvasPath) const;

    // Over `area`, which holds everything the clip lets through.
    void drawGradient(const Canvas::Rect& area);

    // False where the canvas refuses it.
    bool drawExtended(const CanvasGradient& gradient);
    void reportFlatGradient();

    // For a fill that does not go through drawGradient.
    void setFlatColour(const Color& colour);

    Canvas::Path toCanvas(const PathShape& shape, Point origin) const;
    Canvas::Rect toCanvas(const Rect& rect) const;
    Canvas::Transform pointsToCanvas() const;

    // Drops those off the drawn area, and returns what the rest can cover.
    Canvas::Rect keepDrawableGlyphs();
    void drawGlyphs(const std::shared_ptr<const GPU::Texture>& atlas,
                    Text::GlyphFormat format,
                    Span<const Text::GlyphMask> masks,
                    const Color& colour);

    Layer layer;

    // What the canvas has yet to read.
    Vector<std::shared_ptr<const GPU::Texture>> texturesInUse;
    std::optional<CanvasGPU::ComputeColorCanvas> canvas;

    Vector<Text::PlacedGlyph> glyphs;
    Vector<CanvasGPU::MaskPlacement> placements;

    int canvasWidth = 0;
    int canvasHeight = 0;
    float scale = 1.f;
    Point phase;

    // Each holds this painter in its drawnBy.
    Vector<const Layer*> drawnLayers;
    bool outdated = false;

    State state;
    Vector<State> savedStates;

    // The size of savedStates as each open transparency layer began.
    Vector<int> layerStarts;

    Logging::OnceSet reportedCalls;
};
} // namespace eacp::UI
