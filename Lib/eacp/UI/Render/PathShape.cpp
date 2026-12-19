#include "PathShape.h"

#include "../Component/Component.h"
#include "../Host/ComponentHost.h"
#include "ContentHash.h"
#include "MaskCache.h"

#include <cmath>

namespace eacp::UI
{
namespace
{
std::uint64_t hashGeometry(const GPUWidgets::Path& path, GPUWidgets::FillRule rule)
{
    auto hash = ContentHash {};

    hash.mix((int) rule);

    for (const auto& subPath: path.getSubPaths())
    {
        hash.mix((int) subPath.points.size());
        hash.mix(subPath.closed);

        for (const auto& point: subPath.points)
        {
            hash.mix(point.x);
            hash.mix(point.y);
        }
    }

    return hash.get();
}

constexpr auto meshTexelThreshold = 256.f * 256.f;
} // namespace

PathShape::PathShape(Component& ownerToUse)
    : owner(ownerToUse)
{
    owner.addPathShape(*this);
}

PathShape::~PathShape()
{
    owner.removePathShape(*this);

    owner.repaint();
}

void PathShape::setPath(const GPUWidgets::Path& newPath, GPUWidgets::FillRule rule)
{
    auto hash = hashGeometry(newPath, rule);

    if (!path.isEmpty() && hash == geometryHash)
        return;

    path = newPath;
    fillRule = rule;
    geometryHash = hash;

    changed();
}

void PathShape::changed()
{
    dirty = true;

    if (auto* host = owner.getHost(); host != nullptr && host->painting)
    {
        host->pathsSetWhilePainting = true;
        return;
    }

    owner.repaint();
}

void PathShape::setStroke(const GPUWidgets::Path& newPath,
                          const GPUWidgets::StrokeStyle& style)
{
    setPath(GPUWidgets::strokeToFill(newPath, style), GPUWidgets::FillRule::NonZero);
}

void PathShape::setBacking(Backing newBacking)
{
    if (backing == newBacking)
        return;

    backing = newBacking;

    changed();
}

void PathShape::clear()
{
    path.clear();
    geometryHash = 0;
    mesh.clear();
    ready = false;
    dropped = false;
    bounds = {};

    changed();
}

bool PathShape::isEmpty() const
{
    return !ready;
}

Rect PathShape::getBounds() const
{
    return bounds;
}

bool PathShape::buildMesh(float scale)
{
    auto pathBounds = path.getBounds();

    if (backing == Backing::Automatic
        && pathBounds.w * scale * pathBounds.h * scale < meshTexelThreshold)
        return false;

    auto feather = 1.f / scale;

    mesh = GPUWidgets::tessellateAntialiasedFill(path, feather);

    if (mesh.empty())
        return false;

    auto half = feather * 0.5f;

    bounds = {pathBounds.x - half,
              pathBounds.y - half,
              pathBounds.w + feather,
              pathBounds.h + feather};

    ready = true;

    return true;
}

Point PathShape::pixelPhaseOf(Point position, float scale)
{
    auto quantize = [](float coordinate)
    {
        auto fraction = coordinate - std::floor(coordinate);
        auto stepped = std::round(fraction * phaseSteps) / phaseSteps;

        return stepped >= 1.f ? 0.f : stepped;
    };

    return {quantize(position.x * scale), quantize(position.y * scale)};
}

bool PathShape::isAtOtherPhase(Point wanted) const
{
    return ready && mesh.empty() && (phase.x != wanted.x || phase.y != wanted.y);
}

void PathShape::rasterize(CoverageAtlas& atlas,
                          MaskCache& cache,
                          float scale,
                          Point phaseToUse,
                          GPUWidgets::CoverageBatch& batch)
{
    phase = phaseToUse;
    dirty = false;
    ready = false;
    dropped = false;
    sharing = false;
    mesh.clear();

    if (path.isEmpty() || scale <= 0.f)
        return;

    if (backing != Backing::Mask && buildMesh(scale))
        return;

    auto key = MaskCache::keyFor(geometryHash, phase);

    if (publishedKey != 0 && publishedKey != key)
    {
        if (!cache.reclaim(publishedKey))
            placed = false;

        if (publishedGeometry != geometryHash)
            churning = true;

        publishedKey = 0;
    }

    if (const auto* alreadyRasterized = cache.take(key, path, fillRule, phase))
    {
        slot = alreadyRasterized->slot;
        maskUV = alreadyRasterized->maskUV;
        bounds = alreadyRasterized->bounds;
        placed = false;
        ready = true;
        sharing = true;

        return;
    }

    rasterizer.setScale(scale);
    rasterizer.setPixelPhase(phase);
    rasterizer.setPath(path, fillRule);

    if (rasterizer.isEmpty())
        return;

    auto width = rasterizer.getCoverageWidth();
    auto height = rasterizer.getCoverageHeight();

    if (!placed || width > slot.width || height > slot.height)
    {
        if (placed)
            atlas.release(slot);

        slot = atlas.allocate(width, height);
        placed = slot.width > 0;

        if (!placed)
        {
            dropped = true;

            bounds = {};
            return;
        }
    }

    rasterizer.setTarget(atlas.getTexture(), slot.x, slot.y);
    batch.add(rasterizer);

    maskUV = atlas.uvFor(slot.x, slot.y, width, height);
    bounds = rasterizer.getCoveredBounds();
    ready = true;

    if (!churning)
    {
        cache.publish(key, path, fillRule, {slot, maskUV, bounds}, phase);
        publishedKey = key;
        publishedGeometry = geometryHash;
    }
}

PathShape::Backing PathShape::getBacking() const
{
    return backing;
}

bool PathShape::isMeshed() const
{
    return !mesh.empty();
}

bool PathShape::isSharingMask() const
{
    return sharing;
}

Rect PathShape::getMaskUV() const
{
    return maskUV;
}

const Vector<GPUWidgets::MeshVertex>& PathShape::getMesh() const
{
    return mesh;
}

bool PathShape::wasDropped() const
{
    return dropped;
}

void PathShape::invalidate()
{
    dirty = true;
    placed = false;
}

bool PathShape::isDirty() const
{
    return dirty;
}
} // namespace eacp::UI
