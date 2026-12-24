#include "ClipBounds.h"
#include "Clip.h"
#include "Edges.h"

#include <algorithm>
#include <cmath>

namespace eacp::Canvas
{
namespace
{
constexpr auto rectScale = 256.0;
constexpr auto outlineScale = (double) subpixelScale;

struct Extent
{
    void add(Point p)
    {
        left = std::min(left, p.x);
        right = std::max(right, p.x);
        bottom = std::min(bottom, p.y);
        top = std::max(top, p.y);
    }

    bool isEmpty() const { return left > right; }
    bool isFlat() const { return bottom == top; }
    bool isPoint() const { return left == right && bottom == top; }
    bool hasArea() const { return left < right && bottom < top; }

    double left = HUGE_VAL;
    double bottom = HUGE_VAL;
    double right = -HUGE_VAL;
    double top = -HUGE_VAL;
};

double snapTo(double v, double scale)
{
    return std::floor(v * scale + 0.5) / scale;
}

Point snapped(Point p)
{
    return {snapTo(p.x, outlineScale), snapTo(p.y, outlineScale)};
}

Extent snappedExtent(const Rect& rect)
{
    return {snapTo(rect.x, rectScale),
            snapTo(rect.y, rectScale),
            snapTo(rect.x + rect.width, rectScale),
            snapTo(rect.y + rect.height, rectScale)};
}

std::optional<PixelBox>
    pixelsWithin(const Extent& extent, const Extent& area, int height)
{
    auto left = std::max(std::floor(extent.left), area.left);
    auto bottom = std::max(std::floor(extent.bottom), area.bottom);
    auto right = std::min(std::ceil(extent.right), area.right);
    auto top = std::min(std::ceil(extent.top), area.top);

    if (!(left < right) || !(bottom < top))
        return std::nullopt;

    return PixelBox {
        (int) left, height - (int) top, (int) right, height - (int) bottom};
}

// The extent of contours cut to an area as CoreGraphics cuts them. Each run of
// edges between the area's bottom and top starts with a point, moved onto the
// nearer side when it is outside; edges wholly past a side add nothing else, and
// a contour left with one point, or level all along, adds nothing.
class ContourCutter
{
public:
    explicit ContourCutter(const Extent& areaToUse)
        : area(areaToUse)
    {
    }

    void add(const Polygon& polygon)
    {
        auto whole = Extent {};

        for (const auto& point: polygon)
            whole.add(snapped(point));

        if (whole.isFlat())
            return;

        contour = {};
        inRun = false;

        for (auto i = 0; i < polygon.size(); ++i)
            addEdge(polygon[i], polygon[(i + 1) % polygon.size()]);

        if (contour.isEmpty() || contour.isPoint())
            return;

        extent.add({contour.left, contour.bottom});
        extent.add({contour.right, contour.top});
    }

    const Extent& getExtent() const { return extent; }

private:
    bool isBetweenRows(double y) const { return y >= area.bottom && y <= area.top; }

    double toNearerSide(double x) const
    {
        return std::clamp(x, area.left, area.right);
    }

    void addEdge(Point from, Point to)
    {
        if (std::max(from.y, to.y) <= area.bottom
            || std::min(from.y, to.y) >= area.top)
        {
            inRun = false;
            return;
        }

        auto cutAcross = [&](Point p)
        {
            if (isBetweenRows(p.y))
                return p;

            auto y = p.y < area.bottom ? area.bottom : area.top;
            auto x = from.x + (to.x - from.x) * (y - from.y) / (to.y - from.y);
            return Point {x, y};
        };

        auto start = cutAcross(from);
        auto end = cutAcross(to);

        if (!inRun)
            contour.add(snapped({toNearerSide(start.x), start.y}));

        inRun = isBetweenRows(to.y);

        if (std::max(start.x, end.x) < area.left
            || std::min(start.x, end.x) > area.right)
            return;

        auto cutAtSide = [&](Point p)
        {
            auto x = toNearerSide(p.x);

            if (x == p.x)
                return p;

            auto y = from.y + (to.y - from.y) * (x - from.x) / (to.x - from.x);
            return Point {x, y};
        };

        contour.add(snapped(cutAtSide(start)));
        contour.add(snapped(cutAtSide(end)));
    }

    Extent area;
    Extent contour;
    Extent extent;
    bool inRun = false;
};
} // namespace

std::optional<PixelBox> pixelsOfRect(const Rect& rect, int width, int height)
{
    return pixelsWithin(
        snappedExtent(rect), {0.0, 0.0, (double) width, (double) height}, height);
}

PixelBox wholePixelsOf(const Rect& rect, const PixelBox& area, int height)
{
    auto within = [](double position, int low, int high)
    { return position > low ? (int) std::min(position, (double) high) : low; };
    auto column = [&](double x) { return within(x, area.left, area.right); };
    auto row = [&](double y)
    { return height - within(y, height - area.bottom, height - area.top); };

    auto oppositeX = rect.x + rect.width;
    auto oppositeY = rect.y + rect.height;

    return {column(std::floor(std::min(rect.x, oppositeX))),
            row(std::ceil(std::max(rect.y, oppositeY))),
            column(std::ceil(std::max(rect.x, oppositeX))),
            row(std::floor(std::min(rect.y, oppositeY)))};
}

std::optional<PixelBox>
    pixelsOfOutline(const Vector<Polygon>& outline, const PixelBox& area, int height)
{
    auto within = Extent {(double) area.left,
                          (double) (height - area.bottom),
                          (double) area.right,
                          (double) (height - area.top)};
    auto cutter = ContourCutter {within};

    for (const auto& polygon: outline)
        cutter.add(polygon);

    return pixelsWithin(cutter.getExtent(), within, height);
}

void ClipExtent::addBox(const Rect& bounds)
{
    boxes = boxes ? intersectClipRects(*boxes, bounds) : bounds;
}

void ClipExtent::addPath(const Vector<Polygon>& outline)
{
    paths.add(outline);
}

std::optional<PixelBox> ClipExtent::getPixelBox(int width, int height) const
{
    return getPixelBox({0, 0, width, height}, height);
}

std::optional<PixelBox> ClipExtent::getPixelBox(const PixelBox& area,
                                                int height) const
{
    auto within = Extent {(double) area.left,
                          (double) (height - area.bottom),
                          (double) area.right,
                          (double) (height - area.top)};
    auto shared = boxes ? snappedExtent(*boxes) : within;

    if (!shared.hasArea())
        return std::nullopt;

    auto box = pixelsWithin(shared, within, height);

    for (const auto& outline: paths)
    {
        if (!box)
            return std::nullopt;

        box = pixelsOfOutline(outline, *box, height);
    }

    return box;
}
} // namespace eacp::Canvas
