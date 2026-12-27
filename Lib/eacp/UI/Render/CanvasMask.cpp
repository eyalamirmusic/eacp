#include "CanvasMask.h"

#include <eacp/Text/CanvasGlyphs.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace eacp::UI
{
namespace
{
struct Extent
{
    bool isEmpty() const { return left > right; }
    double longestSide() const { return std::max(right - left, top - bottom); }

    void include(Canvas::Point point)
    {
        isFinite = isFinite && Canvas::isFinite(point);
        left = std::min(left, point.x);
        right = std::max(right, point.x);
        bottom = std::min(bottom, point.y);
        top = std::max(top, point.y);
    }

    void expand(double distance)
    {
        left -= distance;
        right += distance;
        bottom -= distance;
        top += distance;
    }

    static constexpr auto unset = std::numeric_limits<double>::max();

    double left = unset;
    double right = -unset;
    double bottom = unset;
    double top = -unset;
    bool isFinite = true;
};

int pointsOf(Canvas::Verb verb)
{
    switch (verb)
    {
        case Canvas::Verb::move:
        case Canvas::Verb::line:
            return 1;
        case Canvas::Verb::quad:
            return 2;
        case Canvas::Verb::cubic:
            return 3;
        case Canvas::Verb::close:
            break;
    }

    return 0;
}

void includePath(Extent& extent, const Canvas::Path& path)
{
    for (const auto& element: path.getElements())
        for (auto i = 0; i < pointsOf(element.verb); ++i)
            extent.include(element.points[(std::size_t) i]);
}

// How far a hairline's coverage reaches from its centreline's points: half its
// band, sqrt(2) / 2 at most, and up to a pixel of slope over the column an end
// falls in, which is stepped whole.
constexpr auto hairlineReach = 1.0 + std::numbers::sqrt2 / 2.0;

Extent extentOf(const Canvas::DeviceStroke& stroke)
{
    auto extent = Extent {};

    for (const auto& line: stroke.hairlines)
        for (const auto& point: line)
            extent.include(point);

    if (!extent.isEmpty())
        extent.expand(std::max(hairlineReach, stroke.capExtension));

    includePath(extent, stroke.outline);
    includePath(extent, stroke.curveRibbons);

    return extent;
}

void translate(Canvas::DeviceStroke& stroke, const Canvas::Transform& offset)
{
    stroke.outline = Canvas::transformed(stroke.outline, offset);
    stroke.curveRibbons = Canvas::transformed(stroke.curveRibbons, offset);

    for (auto& line: stroke.hairlines)
        for (auto& point: line)
            point = offset.apply(point);
}

Canvas::StrokeStyle toCanvasStyle(const GPUWidgets::StrokeStyle& style)
{
    auto converted = Canvas::StrokeStyle {};
    converted.width = style.width;
    converted.miterLimit = style.miterLimit;

    switch (style.cap)
    {
        case GPUWidgets::LineCap::Butt:
            converted.cap = Canvas::LineCap::butt;
            break;
        case GPUWidgets::LineCap::Round:
            converted.cap = Canvas::LineCap::round;
            break;
        case GPUWidgets::LineCap::Square:
            converted.cap = Canvas::LineCap::square;
            break;
    }

    switch (style.join)
    {
        case GPUWidgets::LineJoin::Miter:
            converted.join = Canvas::LineJoin::miter;
            break;
        case GPUWidgets::LineJoin::Round:
            converted.join = Canvas::LineJoin::round;
            break;
        case GPUWidgets::LineJoin::Bevel:
            converted.join = Canvas::LineJoin::bevel;
            break;
    }

    return converted;
}

// Device pixels, y up from the owner's top edge.
Canvas::Transform pixelGridTransform(float scale, Point phase)
{
    return {.a = scale, .d = -scale, .tx = phase.x, .ty = -phase.y};
}
} // namespace

Canvas::Path toCanvasPath(const GPUWidgets::Path& path)
{
    auto converted = Canvas::Path {};

    for (const auto& sub: path.getSubPaths())
    {
        if (sub.points.empty())
            continue;

        converted.moveTo({sub.points[0].x, sub.points[0].y});

        for (auto i = 1; i < sub.points.size(); ++i)
            converted.lineTo({sub.points[i].x, sub.points[i].y});

        if (sub.closed)
            converted.close();
    }

    return converted;
}

Canvas::FillRule toCanvasFillRule(GPUWidgets::FillRule rule)
{
    return rule == GPUWidgets::FillRule::EvenOdd ? Canvas::FillRule::evenOdd
                                                 : Canvas::FillRule::nonZero;
}

void CanvasMask::clear()
{
    coverage = {};
    fillRule = Canvas::FillRule::nonZero;
    covered = {};
    width = 0;
    height = 0;
    tooLarge = false;
}

void CanvasMask::setFill(const GPUWidgets::Path& path,
                         GPUWidgets::FillRule rule,
                         float scale,
                         Point phase)
{
    clear();

    fillRule = toCanvasFillRule(rule);
    coverage.outline =
        Canvas::transformed(toCanvasPath(path), pixelGridTransform(scale, phase));
    placeOnMask(scale, phase);
}

void CanvasMask::setStroke(const GPUWidgets::Path& centreline,
                           const GPUWidgets::StrokeStyle& style,
                           float scale,
                           Point phase)
{
    clear();

    auto stroke = Canvas::deviceStroke(toCanvasPath(centreline),
                                       toCanvasStyle(style),
                                       pixelGridTransform(scale, phase));

    if (!stroke)
        return;

    coverage = *stroke;
    placeOnMask(scale, phase);
}

void CanvasMask::placeOnMask(float scale, Point phase)
{
    auto extent = extentOf(coverage);

    if (extent.isEmpty() || !extent.isFinite)
        return;

    if (extent.longestSide() > Text::largestCanvasMaskSide)
    {
        tooLarge = true;
        return;
    }

    auto left = std::floor(extent.left) - 1.0;
    auto right = std::ceil(extent.right) + 1.0;
    auto bottom = std::floor(extent.bottom) - 1.0;
    auto top = std::ceil(extent.top) + 1.0;

    translate(coverage, {.tx = -left, .ty = -bottom});

    width = (int) (right - left);
    height = (int) (top - bottom);
    covered = {(float) ((left - phase.x) / scale),
               (float) ((-top - phase.y) / scale),
               (float) width / scale,
               (float) height / scale};
}

Canvas::MaskRequest CanvasMask::getRequest() const
{
    return {coverage, fillRule, width, height};
}
} // namespace eacp::UI
