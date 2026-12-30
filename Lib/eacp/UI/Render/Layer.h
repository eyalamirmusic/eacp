#pragma once

#include "../Common.h"

#include <eacp/GPU/Frame/RenderPass.h>
#include <eacp/GPU/Pipeline/RenderPipeline.h>
#include <eacp/GPUWidgets/Path/AffineTransform.h>

#include <functional>
#include <memory>

namespace eacp::UI
{
class CanvasPainter;
class Component;
class GPUComponent;
class Graphics;

// Drawing rendered into a texture of its own and composited as one quad; a
// member of the component that draws it. Usage: UI/README.md, "Layer".
class Layer
{
public:
    explicit Layer(Component& ownerToUse);
    ~Layer();

    Layer(const Layer&) = delete;
    Layer& operator=(const Layer&) = delete;

    // In the owning component's points.
    void setBounds(const Rect& newBounds);
    Rect getBounds() const;

    // Applied as the layer is composited; not a re-render.
    void setOpacity(float newOpacity);
    float getOpacity() const;

    // In the layer's own space, (0, 0) at its top-left. Applied as the layer is
    // composited; not a re-render.
    void setTransform(const GPUWidgets::AffineTransform& newTransform);
    const GPUWidgets::AffineTransform& getTransform() const;

    // Drawn with the origin at the layer's top-left. Called by the host before
    // the frame's pass, only while the layer is dirty.
    std::function<void(Graphics&)> onPaint = [](Graphics&) {};

    // A descendant of the owner drawn into this layer instead of the frame;
    // nullptr clears it. Cut to the bounds. Released when the content is
    // deleted or removed from its parent.
    void setContent(Component* subtreeRoot);
    Component* getContent() const;

    // A pass of the caller's own, viewport set to `contentAreaPixels`. While set,
    // setContent and onPaint are ignored. Assigning it does not mark the layer
    // dirty.
    std::function<void(GPU::RenderPass& pass, const Rect& contentAreaPixels)>
        onRender;

    // Used only with onRender; changing it remakes the texture.
    void setDepth(bool shouldHaveDepth);
    bool hasDepth() const;

    // Brings the depth buffer with it. Used only with onRender; changing it
    // remakes the texture.
    void setStencil(bool shouldHaveStencil);
    bool hasStencil() const;

    // Used only with onRender; changing it remakes the texture. A count the
    // device refuses leaves the layer empty.
    void setSampleCount(int newSampleCount);
    int getSampleCount() const;

    GPU::PixelFormat getColorFormat() const;

    // Renders the content again at the top of the next frame.
    void setDirty();

    bool isEmpty() const;

    const GPU::Texture& getTexture() const;

    // Normalised; the texture may be larger than the content.
    Rect getContentUV() const;

private:
    friend class CanvasPainter;
    friend class ComponentHost;
    friend class Component;
    friend class GPUComponent;
    friend class LayerRenderer;

    void contentChanged();

    // For any change to what compositing the layer shows.
    void repaintCanvases();
    void stopShowing();

    // Called by the host's walk while a frame is being built; asks for no frame.
    void syncFrameBounds(const Rect& newBounds);

    bool rendersOwnPass() const;
    bool rendersFrame() const;
    bool wantsDepth() const;
    bool wantsStencil() const;
    int wantedSampleCount() const;

    bool needsRendering(float scale, Point phase = {}) const;
    bool holdsGlyphsOfOtherEngine(Text::GlyphEngine engine) const;

    static Point pixelPhaseOf(Point position, float scale);

    bool isResampled() const;

    // In texels.
    Rect getContentArea() const;

    // In points from the layer's top left, once rendered.
    Rect getContentBounds() const;

    bool ensureTexture(float scale, Point phase = {});

    // `transform` is about the top left of `content`.
    struct Placement
    {
        Rect content;
        GPUWidgets::AffineTransform transform;
    };

    // Of a layer composited at `destination`.
    Placement getPlacement(const Rect& destination, float pixelScale) const;
    Rect placeOnPixels(const Rect& destination, float pixelScale) const;
    void reportTooLarge(int width, int height);

    void markRendered();

    Component& owner;
    Component* content = nullptr;

    Rect bounds;
    float opacity = 1.f;
    GPUWidgets::AffineTransform transform;

    // Shared with a canvas that has drawn the layer but not submitted that yet.
    std::shared_ptr<GPU::Texture> texture;

    int contentWidth = 0;
    int contentHeight = 0;

    float renderedScale = 0.f;
    Point renderedPhase;
    Text::GlyphEngine renderedGlyphEngine = Text::GlyphEngine::Platform;

    bool depth = false;
    bool stencil = false;
    int sampleCount = 1;

    bool dirty = true;
    bool ready = false;
    bool opaque = false;
    bool reportedTooLarge = false;

    // Set by the GPUComponent that owns this layer.
    GPUComponent* frameComponent = nullptr;

    // Set by the CanvasPainter that owns this layer.
    CanvasPainter* canvasPainter = nullptr;

    // Those whose last painting drew this layer; each takes itself out.
    mutable Vector<CanvasPainter*> drawnBy;
};
} // namespace eacp::UI
