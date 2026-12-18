#include "SVGClip.h"

#include "SVGGeometry.h"

#include <algorithm>
#include <cmath>

namespace eacp::SVG
{
namespace
{
constexpr int maxClipUseDepth = 4;

GPUWidgets::FillRule parseClipRule(const std::string& value)
{
    return value == "evenodd" ? GPUWidgets::FillRule::EvenOdd
                              : GPUWidgets::FillRule::NonZero;
}

bool usesBoundingBox(const SVGElement& clipPath)
{
    return clipPath.attr("clipPathUnits") == "objectBoundingBox";
}

GPUWidgets::AffineTransform contentTransform(const SVGElement& clipPath,
                                             const Graphics::Rect& objectBounds)
{
    if (!usesBoundingBox(clipPath))
        return {};

    return {
        objectBounds.w, 0.f, 0.f, objectBounds.h, objectBounds.x, objectBounds.y};
}

Viewport contentViewport(const SVGElement& clipPath, const Viewport& viewport)
{
    return usesBoundingBox(clipPath) ? Viewport {1.f, 1.f} : viewport;
}

void addClipChild(const SVGElement& element,
                  const ElementsById& byId,
                  const GPUWidgets::AffineTransform& inherited,
                  const Viewport& viewport,
                  float flatness,
                  GPUWidgets::Path& region,
                  int depth)
{
    auto transform = inherited;

    auto own = element.attr("transform");

    if (!own.empty())
        transform = parseTransformMatrix(own).then(transform);

    if (element.tag == "use")
    {
        if (depth >= maxClipUseDepth)
            return;

        auto found = byId.find(hrefId(element));

        if (found == byId.end())
            return;

        auto placed = GPUWidgets::AffineTransform::translation(
                          lengthAttr(element, "x", viewport, LengthAxis::Horizontal),
                          lengthAttr(element, "y", viewport, LengthAxis::Vertical))
                          .then(transform);

        addClipChild(
            *found->second, byId, placed, viewport, flatness, region, depth + 1);
        return;
    }

    if (!isShapeTag(element.tag))
        return;

    auto scale = transform.getScaleFactor();

    if (scale <= 0.f)
        return;

    auto path = buildGeometry(element, viewport, flatness / scale);

    if (path.isEmpty())
        return;

    region.append(path.transformed(transform));
}
} // namespace

bool ClipRegion::isEmpty() const
{
    return path.isEmpty();
}

ClipRegion resolveClipPath(const std::string& reference,
                           const ElementsById& byId,
                           const Graphics::Rect& objectBounds,
                           const Viewport& viewport,
                           float flatness)
{
    auto result = ClipRegion {};

    if (reference.empty())
        return result;

    auto found = byId.find(reference);

    if (found == byId.end() || found->second->tag != "clipPath")
        return result;

    const auto& clipPath = *found->second;

    result.resolved = true;

    auto base = contentTransform(clipPath, objectBounds);
    auto content = contentViewport(clipPath, viewport);

    auto container = PropertyReader {clipPath}("clip-rule");

    auto contributed = 0;
    auto lastRule = GPUWidgets::FillRule::NonZero;

    for (const auto& child: clipPath.children)
    {
        auto before = result.path.getSubPaths().size();

        addClipChild(child, byId, base, content, flatness, result.path, 0);

        if (result.path.getSubPaths().size() == before)
            continue;

        ++contributed;

        auto own = PropertyReader {child}("clip-rule");
        lastRule = parseClipRule(own.empty() ? container : own);
    }

    result.rule = contributed == 1 ? lastRule : GPUWidgets::FillRule::NonZero;

    return result;
}

bool clipUsesBoundingBox(const std::string& reference, const ElementsById& byId)
{
    auto found = byId.find(reference);

    return found != byId.end() && found->second->tag == "clipPath"
           && usesBoundingBox(*found->second);
}

std::optional<Graphics::Rect> asAxisAlignedRect(const GPUWidgets::Path& path)
{
    const auto& subPaths = path.getSubPaths();

    if (subPaths.size() != 1)
        return {};

    const auto& points = subPaths[0].points;
    auto count = points.size();

    auto bounds = path.getBounds();

    if (bounds.w <= 0.f || bounds.h <= 0.f)
        return {};

    constexpr auto relativeCornerTolerance = 1e-4f;
    auto tolerance = std::max(bounds.w, bounds.h) * relativeCornerTolerance;

    auto isNear = [tolerance](float a, float b)
    { return std::abs(a - b) <= tolerance; };

    if (count == 5 && isNear(points[0].x, points[4].x)
        && isNear(points[0].y, points[4].y))
        count = 4;

    if (count != 4)
        return {};

    for (auto index = 0; index < 4; ++index)
    {
        const auto& point = points[index];

        auto onCorner =
            (isNear(point.x, bounds.x) || isNear(point.x, bounds.right()))
            && (isNear(point.y, bounds.y) || isNear(point.y, bounds.bottom()));

        if (!onCorner)
            return {};

        const auto& next = points[(index + 1) % 4];
        auto edgeIsAxisAligned = isNear(point.x, next.x) != isNear(point.y, next.y);

        if (!edgeIsAxisAligned)
            return {};
    }

    return bounds;
}
} // namespace eacp::SVG
