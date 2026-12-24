#include "Clip.h"

#include <algorithm>

namespace eacp::Canvas
{
namespace
{
bool hasCurves(const Path& path)
{
    return std::any_of(
        path.getElements().begin(),
        path.getElements().end(),
        [](const PathElement& element)
        { return element.verb == Verb::quad || element.verb == Verb::cubic; });
}

std::optional<SubpixelBox> boxRouteOf(const Path& path,
                                      const Vector<Polygon>& polygons)
{
    if (hasCurves(path))
        return std::nullopt;

    return findAxisAlignedBox(polygons);
}

void multiplyRoundingDown(Mask& target, const Mask& other)
{
    for (auto i = 0; i < target.pixels.size(); ++i)
        target.pixels[i] = (std::uint8_t) (target.pixels[i] * other.pixels[i] / 255);
}
} // namespace

Rect clipBoundsOf(const Polygon& polygon)
{
    auto left = polygon[0].x;
    auto right = left;
    auto bottom = polygon[0].y;
    auto top = bottom;

    for (const auto& point: polygon)
    {
        left = std::min(left, point.x);
        right = std::max(right, point.x);
        bottom = std::min(bottom, point.y);
        top = std::max(top, point.y);
    }

    return {left, bottom, right - left, top - bottom};
}

Rect intersectClipRects(const Rect& a, const Rect& b)
{
    auto left = std::max(a.x, b.x);
    auto bottom = std::max(a.y, b.y);
    auto right = std::min(a.x + a.width, b.x + b.width);
    auto top = std::min(a.y + a.height, b.y + b.height);
    return {left, bottom, std::max(right - left, 0.0), std::max(top - bottom, 0.0)};
}

void ClipRegion::intersect(const Path& path, FillRule rule, int width, int height)
{
    auto polygons = flatten(path);
    auto box = boxRouteOf(path, polygons);
    auto isFirst = !mask;

    if (box)
        extent.addBox(clipBoundsOf(polygons[0]));
    else
        extent.addPath(polygons);

    if (box && (isFirst || rect))
    {
        rect = extent.getBoxes();
        mask = rasterizeFillRect(*rect, width, height);
        return;
    }

    auto coverage =
        box ? rasterizeBox(*box, width, height)
            : accumulateCoverage(buildEdgePieces(polygons, width, height), rule);
    rect.reset();

    if (mask)
        multiply(*mask, coverage);
    else
        mask = std::move(coverage);
}

std::optional<PixelBox> ClipRegion::getPixelBox(int width, int height) const
{
    return extent.getPixelBox(width, height);
}

Mask ClipRegion::fill(const Path& path, FillRule rule, int width, int height) const
{
    auto polygons = flatten(path);
    auto box = boxRouteOf(path, polygons);

    if (box && rect)
        return rasterizeBox(*box, *rect, width, height);

    if (box)
        return applyMask(rasterizeBox(*box, width, height), true);

    return applyMask(
        accumulateCoverage(buildEdgePieces(polygons, width, height), rule), false);
}

Mask ClipRegion::fillRect(const Rect& r, int width, int height) const
{
    if (rect)
        return rasterizeFillRect(r, *rect, width, height);

    return applyMask(rasterizeFillRect(r, width, height), true);
}

Mask ClipRegion::apply(Mask coverage) const
{
    return applyMask(std::move(coverage), false);
}

Mask ClipRegion::applyMask(Mask coverage, bool coverageIsBox) const
{
    if (!mask)
        return coverage;

    if (coverageIsBox || rect)
        multiplyRoundingDown(coverage, *mask);
    else
        multiply(coverage, *mask);

    return coverage;
}
} // namespace eacp::Canvas
