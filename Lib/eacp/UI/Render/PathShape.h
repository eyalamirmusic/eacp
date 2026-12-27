#pragma once

#include "CoverageAtlas.h"

#include <eacp/GPUWidgets/Path/PathRasterizer.h>
#include <eacp/GPUWidgets/Path/PathStroker.h>
#include <eacp/GPUWidgets/Path/PathTessellator.h>

#include <optional>

namespace eacp::UI
{
class CanvasMask;
class CanvasPainter;
class Component;
class MaskCache;
struct MaskBatches;

// What rasterizes a PathShape's mask. See the UI README, "Path renderers".
enum class PathRenderer
{
    // GPUWidgets' compute kernel.
    Compute,

    // eacp-canvas on the CPU, with CoreGraphics' coverage and strokes.
    Canvas
};

// A component member drawn with Graphics::fillPath. Set the path in resized()
// or when its inputs change; setting it inside paint() costs a second paint().
class PathShape
{
public:
    enum class Backing
    {
        Automatic,
        Mask,

        // Falls back to a mask for geometry that cannot be tessellated.
        Mesh
    };

    // The owner must outlive the shape.
    explicit PathShape(Component& ownerToUse);
    ~PathShape();

    PathShape(const PathShape&) = delete;
    PathShape& operator=(const PathShape&) = delete;

    // Takes effect at the next rasterization.
    void setBacking(Backing newBacking);
    Backing getBacking() const;

    // Empty, the default, follows ComponentHost::setPathRenderer. A meshed shape
    // is drawn the same way under either.
    void setRenderer(std::optional<PathRenderer> newRenderer);
    std::optional<PathRenderer> getRenderer() const;

    bool isMeshed() const;
    bool isSharingMask() const;

    // In the owner's points. Setting the same geometry again does nothing.
    void setPath(const GPUWidgets::Path& newPath,
                 GPUWidgets::FillRule rule = GPUWidgets::FillRule::NonZero);

    // Build the path with a tighter flatness than a fill needs: see
    // GPUWidgets::strokeToFill.
    void setStroke(const GPUWidgets::Path& newPath,
                   const GPUWidgets::StrokeStyle& style);

    void clear();

    // True until a path has been set and rasterized.
    bool isEmpty() const;

    // In the owner's points, snapped out to whole device pixels.
    Rect getBounds() const;

    Rect getMaskUV() const;

    // In the owner's points; empty unless meshed.
    const Vector<GPUWidgets::MeshVertex>& getMesh() const;

    // True from a mask too large to make, or a failed allocation, until the next
    // rasterization.
    bool wasDropped() const;

    // In steps of 1 / phaseSteps of a device pixel.
    static Point pixelPhaseOf(Point position, float scale);

    static constexpr float phaseSteps = 8.f;

private:
    friend class ComponentHost;
    friend class CanvasPainter;

    struct Stroke
    {
        GPUWidgets::Path centreline;
        GPUWidgets::StrokeStyle style;
        std::uint64_t hash = 0;
    };

    struct PreparedMask
    {
        int width = 0;
        int height = 0;
        Rect bounds;
        bool tooLarge = false;
    };

    void rasterize(CoverageAtlas& atlas,
                   MaskCache& cache,
                   float scale,
                   Point phase,
                   PathRenderer hostRenderer,
                   MaskBatches& batches);

    // Zero-sized when there is nothing to cover, or tooLarge.
    PreparedMask prepareMask(PathRenderer rendererToUse, float scale);

    bool isAtOtherPhase(Point wanted) const;

    // Whether the mask was made by another renderer, or from another stroke of
    // the same outline.
    bool needsOtherMask(PathRenderer hostRenderer) const;
    void requestOtherMask();
    std::uint64_t maskHashFor(PathRenderer rendererToUse) const;

    bool buildMesh(float scale);

    void invalidate();

    bool isDirty() const;

    void setOutline(const GPUWidgets::Path& newPath, GPUWidgets::FillRule rule);
    void changed();

    Component& owner;

    GPUWidgets::Path path;
    GPUWidgets::FillRule fillRule = GPUWidgets::FillRule::NonZero;
    std::optional<Stroke> stroke;

    std::optional<PathRenderer> renderer;
    GPUWidgets::PathRasterizer rasterizer;
    OwningPointer<CanvasMask> canvasMask;

    std::uint64_t geometryHash = 0;
    std::uint64_t maskHash = 0;

    Backing backing = Backing::Automatic;

    Vector<GPUWidgets::MeshVertex> mesh;

    CoverageAtlas::Slot slot;

    std::uint64_t publishedKey = 0;
    std::uint64_t publishedGeometry = 0;

    Point phase;

    bool churning = false;
    bool sharing = false;

    Rect maskUV;
    Rect bounds;

    bool dirty = false;
    bool ready = false;
    bool placed = false;
    bool dropped = false;
};
} // namespace eacp::UI
