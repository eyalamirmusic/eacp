#pragma once

#include "DrawList.h"
#include "ImageBatch.h"
#include "LayerRenderer.h"
#include "MeshBatch.h"
#include "ShapeBatch.h"

#include <array>

namespace eacp::UI
{
// Replays recorded draw lists into a pass, in tree order, batching across them.
class DrawPlayer
{
public:
    DrawPlayer(ShapeBatch& shapesToUse,
               MeshBatch& meshesToUse,
               ImageBatch& imagesToUse,
               LayerRenderer& layersToUse,
               Text::TextRenderer& textToUse,
               GPU::RenderPass& passToUse,
               const Rect& surfaceToUse,
               float backingScaleToUse);

    // `origin` and `clip` in surface points. A clip the list records narrows
    // `clip` and ends with the call.
    void play(const DrawList& list, Point origin, const Rect& clip);

    void flush();

    int getClipChangeCount() const;
    int getRendererSwitchCount() const;

private:
    enum class Renderer
    {
        Quads,
        Meshes,
        Images,
        Layers,
        Glyphs
    };

    void playShapes(const DrawList& list, const DrawCommand& command, Point origin);
    void playGlyphs(const DrawList& list, const DrawCommand& command, Point origin);
    void playMesh(const DrawList& list, const DrawCommand& command, Point origin);
    void playLayer(const DrawList& list, const DrawCommand& command, Point origin);
    void playImages(const DrawList& list, const DrawCommand& command, Point origin);

    void prepareToDraw(const Rect& surfaceBounds,
                       Renderer renderer = Renderer::Quads);

    void applyClip(bool changeScissor, bool changeMask);

    void drainInOrder();

    void addPendingText(const Rect& surfaceBounds);
    bool overlapsPendingText(const Rect& surfaceBounds) const;

    static Rect offsetBy(const Rect& rect, Point origin);

    Rect onWholePixels(const Rect& rect) const;

    static GradientFill offsetBy(const GradientFill& gradient, Point origin);

    ShapeBatch& shapes;
    MeshBatch& meshes;
    ImageBatch& images;
    LayerRenderer& layers;
    Text::TextRenderer& text;

    GPU::RenderPass& pass;

    Rect surface;
    float backingScale = 1.f;

    Rect clip;
    ClipMask clipMask;

    Rect appliedClip;
    ClipMask appliedClipMask;

    static constexpr auto maxPendingTextRects = 8;
    std::array<Rect, maxPendingTextRects> pendingText;
    int pendingTextCount = 0;

    int clipChanges = 0;
    int rendererSwitches = 0;
};
} // namespace eacp::UI
