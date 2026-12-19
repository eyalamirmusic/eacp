#pragma once

#include "CoverageAtlas.h"

#include <eacp/GPUWidgets/Path/CoverageBatch.h>
#include <eacp/GPUWidgets/Path/PathRasterizer.h>
#include <eacp/GPUWidgets/Path/PathStroker.h>
#include <eacp/GPUWidgets/Path/PathTessellator.h>

namespace eacp::UI
{
class Component;
class MaskCache;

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

    // True from a failed allocation until the next rasterization.
    bool wasDropped() const;

    // In steps of 1 / phaseSteps of a device pixel.
    static Point pixelPhaseOf(Point position, float scale);

    static constexpr float phaseSteps = 8.f;

private:
    friend class ComponentHost;

    void rasterize(CoverageAtlas& atlas,
                   MaskCache& cache,
                   float scale,
                   Point phase,
                   GPUWidgets::CoverageBatch& batch);

    bool isAtOtherPhase(Point wanted) const;

    bool buildMesh(float scale);

    void invalidate();

    bool isDirty() const;

    void changed();

    Component& owner;

    GPUWidgets::Path path;
    GPUWidgets::FillRule fillRule = GPUWidgets::FillRule::NonZero;
    GPUWidgets::PathRasterizer rasterizer;

    std::uint64_t geometryHash = 0;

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
