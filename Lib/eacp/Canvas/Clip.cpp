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

Mask generalCoverage(Vector<Polygon> polygons,
                     FillRule rule,
                     const BitmapPlace& place)
{
    if (place.isEmpty())
        return {place.canvasWidth, place.canvasHeight};

    if (!place.isWholeCanvas())
    {
        auto toBitmap = place.toBitmap();

        for (auto& polygon: polygons)
            for (auto& point: polygon)
                point = toBitmap.apply(point);
    }

    return place.onCanvas(accumulateCoverage(
        buildEdgePieces(polygons, place.width(), place.height()), rule));
}

bool hasPartialPixels(const Mask& mask)
{
    return std::any_of(mask.pixels.begin(),
                       mask.pixels.end(),
                       [](std::uint8_t value)
                       { return value != 0 && value != 255; });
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

BitmapPlace::BitmapPlace(int width, int height)
    : BitmapPlace({0, 0, width, height}, width, height)
{
}

BitmapPlace::BitmapPlace(const PixelBox& boxToUse, int width, int height)
    : box(boxToUse)
    , canvasWidth(width)
    , canvasHeight(height)
{
}

bool BitmapPlace::isWholeCanvas() const
{
    return box == PixelBox {0, 0, canvasWidth, canvasHeight};
}

Transform BitmapPlace::toBitmap() const
{
    return {1.0,
            0.0,
            0.0,
            1.0,
            -(double) box.left,
            (double) (box.bottom - canvasHeight)};
}

PixelBox BitmapPlace::toBitmap(const PixelBox& boxOnCanvas) const
{
    return {boxOnCanvas.left - box.left,
            boxOnCanvas.top - box.top,
            boxOnCanvas.right - box.left,
            boxOnCanvas.bottom - box.top};
}

Mask BitmapPlace::onCanvas(Mask coverage) const
{
    if (isWholeCanvas())
        return coverage;

    auto mask = Mask {canvasWidth, canvasHeight};

    for (auto row = 0; row < coverage.height; ++row)
        for (auto x = 0; x < coverage.width; ++x)
            mask.at(box.left + x, box.top + row) = coverage.at(x, row);

    return mask;
}

void ClipRegion::intersect(const Path& path, FillRule rule, const BitmapPlace& place)
{
    auto width = place.canvasWidth;
    auto height = place.canvasHeight;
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

    auto coverage = box ? rasterizeBox(*box, width, height)
                        : generalCoverage(std::move(polygons), rule, place);
    rect.reset();

    if (mask)
        multiply(*mask, coverage);
    else
        mask = std::move(coverage);

    maskIsSoft = (maskIsSoft && !box) || hasPartialPixels(*mask);
}

std::optional<PixelBox> ClipRegion::getPixelBox(const BitmapPlace& place) const
{
    return extent.getPixelBox(place.box, place.canvasHeight);
}

ClipEdges ClipRegion::getEdgesWithin(const PixelBox& box) const
{
    if (!mask)
        return ClipEdges::hard;

    if (!rect)
        return maskIsSoft ? ClipEdges::soft : ClipEdges::hard;

    for (auto row = box.top; row < box.bottom; ++row)
        for (auto x = box.left; x < box.right; ++x)
            if (mask->at(x, row) != 255)
                return ClipEdges::soft;

    return ClipEdges::hard;
}

Mask ClipRegion::fill(const Path& path,
                      FillRule rule,
                      const BitmapPlace& place) const
{
    auto width = place.canvasWidth;
    auto height = place.canvasHeight;
    auto polygons = flatten(path);
    auto box = boxRouteOf(path, polygons);

    if (box && rect)
        return rasterizeBox(*box, *rect, width, height);

    if (box)
        return applyMask(rasterizeBox(*box, width, height), true);

    return applyMask(generalCoverage(std::move(polygons), rule, place), false);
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
