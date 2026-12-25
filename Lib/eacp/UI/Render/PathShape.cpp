#include "PathShape.h"

#include "../Component/Component.h"
#include "../Host/ComponentHost.h"
#include "CanvasMask.h"
#include "ContentHash.h"
#include "MaskBatches.h"
#include "MaskCache.h"

#include <cmath>

namespace eacp::UI
{
namespace
{
void mixPoints(ContentHash& hash, const GPUWidgets::Path& path)
{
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
}

std::uint64_t hashGeometry(const GPUWidgets::Path& path, GPUWidgets::FillRule rule)
{
    auto hash = ContentHash {};

    hash.mix((int) rule);
    mixPoints(hash, path);

    return hash.get();
}

std::uint64_t hashStroke(const GPUWidgets::Path& centreline,
                         const GPUWidgets::StrokeStyle& style)
{
    auto hash = ContentHash {};

    hash.mix(style.width);
    hash.mix((int) style.cap);
    hash.mix((int) style.join);
    hash.mix(style.miterLimit);
    mixPoints(hash, centreline);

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
    stroke.reset();
    setOutline(newPath, rule);
}

void PathShape::setOutline(const GPUWidgets::Path& newPath,
                           GPUWidgets::FillRule rule)
{
    auto hash = hashGeometry(newPath, rule);

    if (!path.isEmpty() && hash == geometryHash)
    {
        requestOtherMask();
        return;
    }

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
    auto hash = hashStroke(newPath, style);

    if (!stroke.has_value() || stroke->hash != hash)
        stroke = Stroke {newPath, style, hash};

    setOutline(GPUWidgets::strokeToFill(newPath, style),
               GPUWidgets::FillRule::NonZero);
}

void PathShape::setRenderer(std::optional<PathRenderer> newRenderer)
{
    if (renderer == newRenderer)
        return;

    renderer = newRenderer;

    requestOtherMask();
}

std::optional<PathRenderer> PathShape::getRenderer() const
{
    return renderer;
}

std::uint64_t PathShape::maskHashFor(PathRenderer rendererToUse) const
{
    if (rendererToUse == PathRenderer::Compute)
        return geometryHash;

    auto source = stroke.has_value() ? stroke->hash : geometryHash;
    auto hash = ContentHash {};

    hash.mix((int) rendererToUse);
    hash.mix(stroke.has_value());
    hash.mix((std::uint32_t) source);
    hash.mix((std::uint32_t) (source >> 32));

    return hash.get();
}

bool PathShape::needsOtherMask(PathRenderer hostRenderer) const
{
    if (path.isEmpty() || isMeshed())
        return false;

    return maskHash != maskHashFor(renderer.value_or(hostRenderer));
}

void PathShape::requestOtherMask()
{
    auto* host = owner.getHost();

    if (host != nullptr && !dirty && needsOtherMask(host->getPathRenderer()))
        changed();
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
    stroke.reset();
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

PathShape::PreparedMask PathShape::prepareMask(PathRenderer rendererToUse,
                                               float scale)
{
    if (rendererToUse == PathRenderer::Canvas)
    {
        auto& mask = canvasMask.getOrCreate();

        if (stroke.has_value())
            mask.setStroke(stroke->centreline, stroke->style, scale, phase);
        else
            mask.setFill(path, fillRule, scale, phase);

        return {mask.getWidth(),
                mask.getHeight(),
                mask.getCoveredBounds(),
                mask.isTooLarge()};
    }

    rasterizer.setScale(scale);
    rasterizer.setPixelPhase(phase);
    rasterizer.setPath(path, fillRule);

    if (rasterizer.isEmpty())
        return {};

    return {rasterizer.getCoverageWidth(),
            rasterizer.getCoverageHeight(),
            rasterizer.getCoveredBounds()};
}

void PathShape::rasterize(CoverageAtlas& atlas,
                          MaskCache& cache,
                          float scale,
                          Point phaseToUse,
                          PathRenderer hostRenderer,
                          MaskBatches& batches)
{
    auto rendererToUse = renderer.value_or(hostRenderer);
    auto usesCanvas = rendererToUse == PathRenderer::Canvas;

    maskHash = maskHashFor(rendererToUse);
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

    const auto& source =
        usesCanvas && stroke.has_value() ? stroke->centreline : path;
    auto key = MaskCache::keyFor(maskHash, phase);
    auto variant = usesCanvas ? maskHash : 0;

    if (publishedKey != 0 && publishedKey != key)
    {
        if (!cache.reclaim(publishedKey))
            placed = false;

        if (publishedGeometry != geometryHash)
            churning = true;

        publishedKey = 0;
    }

    if (const auto* alreadyRasterized =
            cache.take(key, source, fillRule, phase, variant))
    {
        slot = alreadyRasterized->slot;
        maskUV = alreadyRasterized->maskUV;
        bounds = alreadyRasterized->bounds;
        placed = false;
        ready = true;
        sharing = true;

        return;
    }

    auto [width, height, coveredBounds, tooLarge] =
        prepareMask(rendererToUse, scale);

    if (width <= 0 || height <= 0)
    {
        dropped = tooLarge;
        bounds = {};
        return;
    }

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

    if (usesCanvas)
    {
        batches.canvas.add(*canvasMask, slot.x, slot.y);
    }
    else
    {
        rasterizer.setTarget(atlas.getTexture(), slot.x, slot.y);
        batches.compute.add(rasterizer);
    }

    maskUV = atlas.uvFor(slot.x, slot.y, width, height);
    bounds = coveredBounds;
    ready = true;

    if (!churning)
    {
        cache.publish(key, source, fillRule, {slot, maskUV, bounds}, phase, variant);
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
