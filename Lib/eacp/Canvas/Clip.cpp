#include "Clip.h"

#include <algorithm>
#include <cmath>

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

SubpixelBox boxWithin(const SubpixelBox& box, const BitmapPlace& place)
{
    auto left = place.box.left * subpixelScale;
    auto bottom = (place.canvasHeight - place.box.bottom) * subpixelScale;
    return {
        box.left - left, box.bottom - bottom, box.right - left, box.top - bottom};
}

bool isWholePixels(const SubpixelBox& box)
{
    return box.left % subpixelScale == 0 && box.bottom % subpixelScale == 0
           && box.right % subpixelScale == 0 && box.top % subpixelScale == 0;
}

// A path's coverage of the bitmap at `place`, by the route of any path.
Mask generalCoverage(Vector<Polygon> polygons,
                     FillRule rule,
                     const BitmapPlace& place)
{
    if (place.isEmpty())
        return {place.width(), place.height()};

    if (!place.isWholeCanvas())
    {
        auto toBitmap = place.toBitmap();

        for (auto& polygon: polygons)
            for (auto& point: polygon)
                point = toBitmap.apply(point);
    }

    auto origin = EdgeOrigin {place.box.left, place.canvasHeight - place.box.bottom};
    return accumulateCoverage(
        buildEdgePieces(polygons, place.width(), place.height(), origin), rule);
}

// A mask of the pixels of `from` as one of those of `to`, 0 where it had none.
Mask reframed(const Mask& mask, const PixelBox& from, const PixelBox& to)
{
    auto result = Mask {to.right - to.left, to.bottom - to.top};
    auto shared = intersectBoxes(from, to);

    for (auto row = shared.top; row < shared.bottom; ++row)
        for (auto x = shared.left; x < shared.right; ++x)
            result.at(x - to.left, row - to.top) =
                mask.at(x - from.left, row - from.top);

    return result;
}

// The rect from the bitmap's corner, its sides quantized from the canvas's.
Rect rectWithin(const Rect& rect, const BitmapPlace& place)
{
    if (place.isWholeCanvas())
        return rect;

    auto r = quantizedFillRect(rect);
    return {r.x - place.box.left,
            r.y - (place.canvasHeight - place.box.bottom),
            r.width,
            r.height};
}

std::optional<PixelBox> boxWithin(const std::optional<PixelBox>& box,
                                  const BitmapPlace& place)
{
    if (!box)
        return std::nullopt;

    return place.toBitmap(*box);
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
    : BitmapPlace(boxToUse, {0, 0, width, height}, width, height)
{
}

BitmapPlace::BitmapPlace(const PixelBox& boxToUse,
                         const PixelBox& frameToUse,
                         int width,
                         int height)
    : box(boxToUse)
    , frame(frameToUse)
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

Rect BitmapPlace::fromTop(const Rect& rectOnCanvas) const
{
    return {rectOnCanvas.x - box.left,
            (double) (canvasHeight - box.top) - rectOnCanvas.y - rectOnCanvas.height,
            rectOnCanvas.width,
            rectOnCanvas.height};
}

Transform BitmapPlace::fromTop() const
{
    return {
        1.0, 0.0, 0.0, -1.0, (double) -box.left, (double) (canvasHeight - box.top)};
}

Mask BitmapPlace::inFrame(Mask coverage) const
{
    if (box == frame)
        return coverage;

    return reframed(coverage, box, frame);
}

BitmapPlace BitmapPlace::framePlace() const
{
    return {frame, frame, canvasWidth, canvasHeight};
}

ShapeCoverage coverageOf(const Path& path, FillRule rule, const BitmapPlace& place)
{
    auto polygons = flatten(path);

    if (auto box = boxRouteOf(path, polygons))
        return {rasterizeBox(boxWithin(*box, place), place.width(), place.height()),
                true};

    return {generalCoverage(std::move(polygons), rule, place), false};
}

ShapeCoverage coverageOfFillRect(const Rect& rect, const BitmapPlace& place)
{
    return {rasterizeFillRect(rect, place.box, place.canvasHeight), true};
}

void ClipRegion::intersect(const Path& path, FillRule rule, const BitmapPlace& place)
{
    auto framed = place.framePlace();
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
        mask = rasterizeFillRect(*rect, place.frame, place.canvasHeight);
        frame = place.frame;
        return;
    }

    auto coverage =
        box ? rasterizeBox(boxWithin(*box, framed), framed.width(), framed.height())
            : place.inFrame(generalCoverage(std::move(polygons), rule, place));

    if (mask)
        multiply(coverage, maskIn(framed));

    mask = std::move(coverage);
    frame = place.frame;
    rect.reset();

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

    if (intersectBoxes(box, frame) != box)
        return ClipEdges::soft;

    for (auto row = box.top; row < box.bottom; ++row)
        for (auto x = box.left; x < box.right; ++x)
            if (mask->at(x - frame.left, row - frame.top) != 255)
                return ClipEdges::soft;

    return ClipEdges::hard;
}

Mask ClipRegion::fill(const Path& path,
                      FillRule rule,
                      const BitmapPlace& place,
                      const std::optional<PixelBox>& shadowedClip) const
{
    auto framed = place.framePlace();
    auto width = framed.width();
    auto height = framed.height();
    auto polygons = flatten(path);
    auto box = boxRouteOf(path, polygons);

    if (box && rect)
        return rasterizeBox(boxWithin(*box, framed),
                            rectWithin(*rect, framed),
                            width,
                            height,
                            isWholePixels(*box) ? std::nullopt
                                                : boxWithin(shadowedClip, framed));

    if (box)
        return apply(
            rasterizeBox(boxWithin(*box, framed), width, height), place, true);

    return apply(place.inFrame(generalCoverage(std::move(polygons), rule, place)),
                 place);
}

Mask ClipRegion::fillRect(const Rect& r,
                          const BitmapPlace& place,
                          const std::optional<PixelBox>& shadowedClip) const
{
    auto framed = place.framePlace();

    if (rect)
        return rasterizeFillRect(rectWithin(r, framed),
                                 rectWithin(*rect, framed),
                                 framed.width(),
                                 framed.height(),
                                 boxWithin(shadowedClip, framed));

    return apply(rasterizeFillRect(r, place.frame, place.canvasHeight), place, true);
}

bool ClipRegion::isPartialRect() const
{
    return rect && !hasWholeSides(*rect);
}

Mask ClipRegion::apply(Mask coverage,
                       const BitmapPlace& place,
                       bool coverageIsBox) const
{
    if (!mask)
        return coverage;

    auto applyMask = [&](const Mask& clipMask)
    {
        if (coverageIsBox || rect)
            multiplyRoundingDown(coverage, clipMask);
        else
            multiply(coverage, clipMask);
    };

    if (frame == place.frame)
        applyMask(*mask);
    else
        applyMask(maskIn(place.framePlace()));

    return coverage;
}

Mask ClipRegion::maskIn(const BitmapPlace& framePlace) const
{
    if (rect)
        return rasterizeFillRect(*rect, framePlace.box, framePlace.canvasHeight);

    return reframed(*mask, frame, framePlace.box);
}
} // namespace eacp::Canvas
