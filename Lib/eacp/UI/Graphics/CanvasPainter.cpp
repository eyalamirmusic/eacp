#include "CanvasPainter.h"

#include "../Component/Component.h"
#include "../Render/CanvasMask.h"
#include "RepeatedGradient.h"

#include <eacp/Canvas/Flatten.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <utility>

namespace eacp::UI
{
namespace
{
struct SameMode
{
    BlendMode ours;
    Canvas::BlendMode theirs;
};

constexpr bool areAllBlendModesInOrder(std::initializer_list<SameMode> modes)
{
    auto next = 0;

    for (auto [ours, theirs]: modes)
    {
        if ((int) ours != next || (int) theirs != next)
            return false;

        ++next;
    }

    return next == (int) Canvas::BlendMode::plusLighter + 1;
}

static_assert(areAllBlendModesInOrder(
    {{BlendMode::normal, Canvas::BlendMode::normal},
     {BlendMode::multiply, Canvas::BlendMode::multiply},
     {BlendMode::screen, Canvas::BlendMode::screen},
     {BlendMode::overlay, Canvas::BlendMode::overlay},
     {BlendMode::darken, Canvas::BlendMode::darken},
     {BlendMode::lighten, Canvas::BlendMode::lighten},
     {BlendMode::colorDodge, Canvas::BlendMode::colorDodge},
     {BlendMode::colorBurn, Canvas::BlendMode::colorBurn},
     {BlendMode::softLight, Canvas::BlendMode::softLight},
     {BlendMode::hardLight, Canvas::BlendMode::hardLight},
     {BlendMode::difference, Canvas::BlendMode::difference},
     {BlendMode::exclusion, Canvas::BlendMode::exclusion},
     {BlendMode::hue, Canvas::BlendMode::hue},
     {BlendMode::saturation, Canvas::BlendMode::saturation},
     {BlendMode::color, Canvas::BlendMode::color},
     {BlendMode::luminosity, Canvas::BlendMode::luminosity},
     {BlendMode::copy, Canvas::BlendMode::copy},
     {BlendMode::clear, Canvas::BlendMode::clear},
     {BlendMode::sourceIn, Canvas::BlendMode::sourceIn},
     {BlendMode::sourceOut, Canvas::BlendMode::sourceOut},
     {BlendMode::sourceAtop, Canvas::BlendMode::sourceAtop},
     {BlendMode::destinationOver, Canvas::BlendMode::destinationOver},
     {BlendMode::destinationIn, Canvas::BlendMode::destinationIn},
     {BlendMode::destinationOut, Canvas::BlendMode::destinationOut},
     {BlendMode::destinationAtop, Canvas::BlendMode::destinationAtop},
     {BlendMode::exclusiveOr, Canvas::BlendMode::exclusiveOr},
     {BlendMode::plusDarker, Canvas::BlendMode::plusDarker},
     {BlendMode::plusLighter, Canvas::BlendMode::plusLighter}}));

// In pixels, what the canvas rounds away of a shadow's offset and blur.
constexpr auto shadowRounding = 2.0;

constexpr auto cornerControl = 4.0 / 3.0 * (std::numbers::sqrt2 - 1.0);

// Each corner's horizontal and vertical radius.
struct CornerEllipses
{
    static CornerEllipses circular(const CornerRadii& radii)
    {
        return {{radii.topLeft, radii.topLeft},
                {radii.topRight, radii.topRight},
                {radii.bottomRight, radii.bottomRight},
                {radii.bottomLeft, radii.bottomLeft}};
    }

    Canvas::Point topLeft;
    Canvas::Point topRight;
    Canvas::Point bottomRight;
    Canvas::Point bottomLeft;
};

Canvas::Rect toCanvasRect(const Rect& rect)
{
    return {rect.x, rect.y, rect.w, rect.h};
}

Canvas::Transform translation(Point by)
{
    return {1.0, 0.0, 0.0, 1.0, by.x, by.y};
}

Canvas::Transform toCanvasTransform(const GPUWidgets::AffineTransform& transform)
{
    return {transform.a,
            transform.b,
            transform.c,
            transform.d,
            transform.tx,
            transform.ty};
}

void addCorner(Canvas::Path& path,
               Canvas::Point from,
               Canvas::Point corner,
               Canvas::Point to)
{
    auto towardCorner = [&](Canvas::Point point)
    {
        return Canvas::Point {point.x + (corner.x - point.x) * cornerControl,
                              point.y + (corner.y - point.y) * cornerControl};
    };

    path.lineTo(from);

    if (from.x != to.x && from.y != to.y)
        path.cubicTo(towardCorner(from), towardCorner(to), to);
}

// With y down.
void addRoundedRect(Canvas::Path& path,
                    const Canvas::Rect& rect,
                    const CornerEllipses& corners)
{
    auto left = rect.x;
    auto top = rect.y;
    auto right = rect.x + rect.width;
    auto bottom = rect.y + rect.height;
    const auto& [topLeft, topRight, bottomRight, bottomLeft] = corners;

    path.moveTo({left + topLeft.x, top});
    addCorner(
        path, {right - topRight.x, top}, {right, top}, {right, top + topRight.y});
    addCorner(path,
              {right, bottom - bottomRight.y},
              {right, bottom},
              {right - bottomRight.x, bottom});
    addCorner(path,
              {left + bottomLeft.x, bottom},
              {left, bottom},
              {left, bottom - bottomLeft.y});
    addCorner(path, {left, top + topLeft.y}, {left, top}, {left + topLeft.x, top});
    path.close();
}

Canvas::Path pathOf(const RoundedRect& shape)
{
    auto path = Canvas::Path {};
    addRoundedRect(path,
                   toCanvasRect(shape.rect),
                   CornerEllipses::circular(fittedRadii(shape)));
    return path;
}

// In pixels, y down, once `toPixels` has placed it.
struct PixelRoundedRect
{
    Canvas::Rect rect;
    CornerEllipses corners;
    Canvas::Transform toPixels {};
};

double rightOf(const Canvas::Rect& rect)
{
    return rect.x + rect.width;
}

double bottomOf(const Canvas::Rect& rect)
{
    return rect.y + rect.height;
}

bool isEmpty(const Canvas::Rect& rect)
{
    return !(rect.width > 0.0) || !(rect.height > 0.0);
}

Canvas::Rect rectBetween(double left, double top, double right, double bottom)
{
    return {left, top, right - left, bottom - top};
}

bool meets(const Canvas::Rect& a, const Canvas::Rect& b)
{
    return !isEmpty(Canvas::intersectClipRects(a, b));
}

Canvas::Rect grownBy(const Canvas::Rect& rect, double amount)
{
    return {rect.x - amount,
            rect.y - amount,
            rect.width + amount * 2.0,
            rect.height + amount * 2.0};
}

Canvas::Rect rectAround(const Canvas::Rect& a, const Canvas::Rect& b)
{
    return rectBetween(std::min(a.x, b.x),
                       std::min(a.y, b.y),
                       std::max(rightOf(a), rightOf(b)),
                       std::max(bottomOf(a), bottomOf(b)));
}

Vector<Canvas::Point> outlineOf(const Canvas::Rect& rect)
{
    auto outline = Vector<Canvas::Point> {};
    outline.add({rect.x, rect.y});
    outline.add({rightOf(rect), rect.y});
    outline.add({rightOf(rect), bottomOf(rect)});
    outline.add({rect.x, bottomOf(rect)});

    return outline;
}

// The outline must have a point.
Canvas::Rect boundsOf(const Vector<Canvas::Point>& outline,
                      const Canvas::Transform& transform)
{
    auto first = transform.apply(outline[0]);
    auto bounds = Canvas::Rect {first.x, first.y, 0.0, 0.0};

    for (const auto& point: outline)
    {
        auto [x, y] = transform.apply(point);
        bounds = rectAround(bounds, {x, y, 0.0, 0.0});
    }

    return bounds;
}

Canvas::Rect boundsOf(const Canvas::Rect& rect, const Canvas::Transform& transform)
{
    return transform.isIdentity() ? rect : boundsOf(outlineOf(rect), transform);
}

double determinantOf(const Canvas::Transform& transform)
{
    return transform.a * transform.d - transform.b * transform.c;
}

// The determinant must not be 0.
Canvas::Transform inverseOf(const Canvas::Transform& transform)
{
    const auto& [a, b, c, d, tx, ty] = transform;
    auto determinant = determinantOf(transform);

    return {d / determinant,
            -b / determinant,
            -c / determinant,
            a / determinant,
            (c * ty - d * tx) / determinant,
            (b * tx - a * ty) / determinant};
}

// The length a unit one shrinks to at most.
double narrowestScaleOf(const Canvas::Transform& transform)
{
    const auto& [a, b, c, d, tx, ty] = transform;
    auto widest = (std::hypot(a + d, b - c) + std::hypot(a - d, b + c)) * 0.5;

    return std::abs(determinantOf(transform)) / widest;
}

// Whether it is one in floats, its determinant more than their rounding.
bool isInvertible(const GPUWidgets::AffineTransform& transform)
{
    const auto& [a, b, c, d, tx, ty] = toCanvasTransform(transform);
    auto rounding = (std::abs(a * d) + std::abs(b * c))
                    * (double) std::numeric_limits<float>::epsilon();

    return std::abs(a * d - b * c) > rounding;
}

// Whether it takes a component's points into a float's range, and back.
bool isWithinReach(const Canvas::Transform& transform)
{
    constexpr auto farthest = 1e30;

    auto isNear = [](const Canvas::Transform& map)
    {
        for (auto value: {map.a, map.b, map.c, map.d, map.tx, map.ty})
            if (!(std::abs(value) <= farthest))
                return false;

        return true;
    };

    return determinantOf(transform) != 0.0 && isNear(transform)
           && isNear(inverseOf(transform));
}

// A turn by a multiple of 90 degrees comes with the rounding of pi in a float,
// which would take whole pixels off the grid.
Canvas::Transform withExactQuarterTurn(const Canvas::Transform& transform)
{
    constexpr auto rounding = 4.0 * (double) std::numeric_limits<float>::epsilon();

    auto isNothingBeside = [](double a, double b, double c, double d)
    {
        return std::max(std::abs(a), std::abs(b))
               <= std::min(std::abs(c), std::abs(d)) * rounding;
    };

    auto exact = transform;

    if (isNothingBeside(exact.a, exact.d, exact.b, exact.c))
        exact.a = exact.d = 0.0;
    else if (isNothingBeside(exact.b, exact.c, exact.a, exact.d))
        exact.b = exact.c = 0.0;

    return exact;
}

bool keepsSidesAlongAxes(const Canvas::Transform& transform)
{
    return (transform.b == 0.0 && transform.c == 0.0)
           || (transform.a == 0.0 && transform.d == 0.0);
}

// Neither rotated, sheared nor mirrored.
bool isUpright(const GPUWidgets::AffineTransform& transform)
{
    return transform.b == 0.f && transform.c == 0.f && transform.a >= 0.f
           && transform.d >= 0.f;
}

// The part of a convex outline where `distance`, which is linear, is not negative.
template <typename Distance>
Vector<Canvas::Point> cutTo(const Vector<Canvas::Point>& outline,
                            const Distance& distance)
{
    auto result = Vector<Canvas::Point> {};

    for (auto i = 0; i < outline.size(); ++i)
    {
        const auto& from = outline[i];
        const auto& to = outline[i + 1 < outline.size() ? i + 1 : 0];
        auto before = distance(from);
        auto after = distance(to);

        if (before >= 0.0)
            result.add(from);

        if ((before > 0.0 && after < 0.0) || (before < 0.0 && after > 0.0))
        {
            auto along = before / (before - after);
            result.add({from.x + (to.x - from.x) * along,
                        from.y + (to.y - from.y) * along});
        }
    }

    return result;
}

double areaOf(const Vector<Canvas::Point>& outline)
{
    auto twice = 0.0;

    for (auto i = 2; i < outline.size(); ++i)
    {
        const auto& start = outline[0];
        const auto& a = outline[i - 1];
        const auto& b = outline[i];
        twice +=
            (a.x - start.x) * (b.y - start.y) - (a.y - start.y) * (b.x - start.x);
    }

    return std::abs(twice) * 0.5;
}

// The part of a convex outline within `rect` as `toOutline` places it; none where
// only rounding is left.
Vector<Canvas::Point> cutTo(const Vector<Canvas::Point>& outline,
                            const Canvas::Rect& rect,
                            const Canvas::Transform& toOutline)
{
    constexpr auto nothing = 1e-9;

    auto toRect = inverseOf(toOutline);
    auto right = rightOf(rect);
    auto bottom = bottomOf(rect);

    auto afterLeft = [&](Canvas::Point p) { return toRect.apply(p).x - rect.x; };
    auto beforeRight = [&](Canvas::Point p) { return right - toRect.apply(p).x; };
    auto belowTop = [&](Canvas::Point p) { return toRect.apply(p).y - rect.y; };
    auto aboveBottom = [&](Canvas::Point p) { return bottom - toRect.apply(p).y; };

    auto result = cutTo(outline, afterLeft);
    result = cutTo(result, beforeRight);
    result = cutTo(result, belowTop);
    result = cutTo(result, aboveBottom);

    return areaOf(result) > nothing ? result : Vector<Canvas::Point> {};
}

Canvas::Rect snappedOut(const Canvas::Rect& rect)
{
    return rectBetween(std::floor(rect.x),
                       std::floor(rect.y),
                       std::ceil(rightOf(rect)),
                       std::ceil(bottomOf(rect)));
}

// The corner, or a square one where it leaves alone all that is `across` and `down`
// or more from it.
Canvas::Point cornerWithin(Canvas::Point radii, double across, double down)
{
    auto x = radii.x - across;
    auto y = radii.y - down;
    auto cuts = x > 0.0 && y > 0.0 && std::hypot(x / radii.x, y / radii.y) > 1.0;

    return cuts ? radii : Canvas::Point {};
}

// The same shape within `area`, which it must meet, with its sides brought in
// until they and their corners lie just outside.
PixelRoundedRect broughtNear(const PixelRoundedRect& shape, const Canvas::Rect& area)
{
    const auto& rect = shape.rect;
    auto fromLeft = area.x - rect.x;
    auto fromTop = area.y - rect.y;
    auto fromRight = rightOf(rect) - rightOf(area);
    auto fromBottom = bottomOf(rect) - bottomOf(area);

    auto corners = CornerEllipses {
        cornerWithin(shape.corners.topLeft, fromLeft, fromTop),
        cornerWithin(shape.corners.topRight, fromRight, fromTop),
        cornerWithin(shape.corners.bottomRight, fromRight, fromBottom),
        cornerWithin(shape.corners.bottomLeft, fromLeft, fromBottom)};
    const auto& [topLeft, topRight, bottomRight, bottomLeft] = corners;

    auto left = std::max(rect.x, area.x - std::max(topLeft.x, bottomLeft.x));
    auto top = std::max(rect.y, area.y - std::max(topLeft.y, topRight.y));
    auto right =
        std::min(rightOf(rect), rightOf(area) + std::max(topRight.x, bottomRight.x));
    auto bottom = std::min(bottomOf(rect),
                           bottomOf(area) + std::max(bottomLeft.y, bottomRight.y));

    return {rectBetween(left, top, right, bottom), corners, shape.toPixels};
}

struct ShapePart
{
    Canvas::Path path;
    Canvas::Rect bounds;
};

// As much of the shape, in pixels, as shows within `area`, or none.
std::optional<ShapePart> partWithin(const PixelRoundedRect& shape,
                                    const Canvas::Rect& area)
{
    auto isPlaced = !shape.toPixels.isIdentity();
    auto within = isPlaced ? boundsOf(area, inverseOf(shape.toPixels)) : area;

    if (!meets(shape.rect, within))
        return std::nullopt;

    auto part = broughtNear(shape, within);
    auto path = Canvas::Path {};
    addRoundedRect(path, part.rect, part.corners);

    return ShapePart {Canvas::transformed(path, shape.toPixels),
                      boundsOf(part.rect, shape.toPixels)};
}

bool isFinite(const ShadowShape& shadow)
{
    const auto& [box, radii, offset, blurRadius, spread, inset] = shadow;

    for (auto value: {box.x,
                      box.y,
                      box.w,
                      box.h,
                      radii.topLeft,
                      radii.topRight,
                      radii.bottomRight,
                      radii.bottomLeft,
                      offset.x,
                      offset.y,
                      blurRadius,
                      spread})
        if (!std::isfinite(value))
            return false;

    return true;
}

// What is blurred: the box spread and offset. For an inset shadow it is the part
// left light.
RoundedRect spreadBox(const ShadowShape& shadow)
{
    const auto& [box, radii, offset, blurRadius, spread, inset] = shadow;
    auto grow = inset ? -spread : spread;
    auto grown = [grow](float radius)
    { return radius > 0.f ? std::max(0.f, radius + grow) : 0.f; };

    return {{box.x + offset.x - grow,
             box.y + offset.y - grow,
             box.w + grow * 2.f,
             box.h + grow * 2.f},
            {grown(radii.topLeft),
             grown(radii.topRight),
             grown(radii.bottomRight),
             grown(radii.bottomLeft)}};
}

// `blurred`, or for an inset shadow all but it, as far as `area` can tell; for the
// even-odd rule.
ShapePart
    casterOf(const PixelRoundedRect& blurred, const Canvas::Rect& area, bool isInset)
{
    auto caster = ShapePart {.path = {}, .bounds = area};

    if (auto part = partWithin(blurred, area))
    {
        caster = *part;

        if (isInset)
            caster.bounds = grownBy(rectAround(part->bounds, area), 1.0);
    }

    if (isInset)
        caster.path.addRect(caster.bounds);

    return caster;
}

// The side of the box's edge its shadow shows on, within `area`, for the even-odd
// rule.
Canvas::Path
    sideShadowed(const PixelRoundedRect& box, const Canvas::Rect& area, bool isInset)
{
    auto side = Canvas::Path {};
    auto around = area;

    if (auto part = partWithin(box, area))
    {
        side = part->path;
        around = rectAround(part->bounds, area);
    }

    if (!isInset)
        side.addRect(grownBy(around, 1.0));

    return side;
}

struct BorderHole
{
    Canvas::Rect rect;
    CornerEllipses corners;

    // A corner was cut down to fit, which can carry the hole past the border's
    // own rounded corner.
    bool reachesPastBorder = false;
};

// Corners up to half the box shrink to half the hole, as ShapeBatch's do.
double shareOfHole(double radius, const Rect& box)
{
    return radius * 2.0 <= std::min(box.w, box.h) ? 0.5 : 1.0;
}

// The box must be wider and taller than its borders.
BorderHole holeInside(const RoundedRect& shape, const BorderWidths& widths)
{
    auto hole = BorderHole {};
    hole.rect = {shape.rect.x + (double) widths.left,
                 shape.rect.y + (double) widths.top,
                 (double) shape.rect.w - widths.left - widths.right,
                 (double) shape.rect.h - widths.top - widths.bottom};

    auto cornerInside = [&](double radius, double across, double down)
    {
        auto x = radius - across;
        auto y = radius - down;

        if (x <= 0.0 || y <= 0.0)
            return Canvas::Point {};

        auto share = shareOfHole(radius, shape.rect);
        auto fit = std::min(
            {1.0, hole.rect.width * share / x, hole.rect.height * share / y});
        hole.reachesPastBorder = hole.reachesPastBorder || fit < 1.0;

        return Canvas::Point {x * fit, y * fit};
    };

    auto radii = fittedRadii(shape);
    hole.corners.topLeft = cornerInside(radii.topLeft, widths.left, widths.top);
    hole.corners.topRight = cornerInside(radii.topRight, widths.right, widths.top);
    hole.corners.bottomRight =
        cornerInside(radii.bottomRight, widths.right, widths.bottom);
    hole.corners.bottomLeft =
        cornerInside(radii.bottomLeft, widths.left, widths.bottom);

    return hole;
}

double locationOf(const GradientStop& stop)
{
    return std::isnan(stop.position) ? 0.0
                                     : std::clamp((double) stop.position, 0.0, 1.0);
}

// The canvas starts from the last stop at 0 and GradientRamps from the first, so
// the others there move just past it.
Vector<Canvas::GradientStop> toCanvasStops(const Vector<GradientStop>& stops)
{
    constexpr auto justPastStart = 1e-30;

    auto result = Vector<Canvas::GradientStop> {};
    result.reserve(stops.size());
    auto hasStart = false;

    for (const auto& stop: stops)
    {
        auto location = locationOf(stop);

        if (location == 0.0 && std::exchange(hasStart, true))
            location = justPastStart;

        const auto& colour = stop.color;
        result.add({location, colour.r, colour.g, colour.b, colour.a});
    }

    return result;
}

Color lastColourOf(const Vector<GradientStop>& stops)
{
    auto last = 0;

    for (auto i = 1; i < stops.size(); ++i)
        if (locationOf(stops[i]) >= locationOf(stops[last]))
            last = i;

    return stops[last].color;
}

bool isFinite(const CanvasGradient& gradient)
{
    auto reachesFinitePoint = gradient.kind == Gradient::Kind::Radial
                                  ? std::isfinite(gradient.radius)
                                  : Canvas::isFinite(gradient.end);

    return reachesFinitePoint && Canvas::isFinite(gradient.start)
           && Canvas::isFinite(gradient.toCanvas);
}

int pointCountOf(Canvas::Verb verb)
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
            return 0;
    }

    return 0;
}

// Such a mode clears a landing layer's whole area, where a shape in it changes
// only the pixels it covers.
bool clearsOutsideItsSource(BlendMode mode)
{
    switch (mode)
    {
        case BlendMode::copy:
        case BlendMode::clear:
        case BlendMode::sourceIn:
        case BlendMode::sourceOut:
        case BlendMode::destinationIn:
        case BlendMode::destinationAtop:
            return true;
        default:
            return false;
    }
}
} // namespace

struct CanvasPainter::PlacedGradient
{
    CanvasGradient gradient;
    std::optional<RepeatedGradient> repeated;

    // What fills take instead where the canvas cannot draw the gradient.
    Color flatColour;
    bool isFlat = false;
};

struct CanvasPainter::ShadowGroup
{
    ShadowGroup(CanvasPainter& painter, const Canvas::Rect& area)
        : canvas(*painter.canvas)
        , hasShadow(canvas.hasShadow())
        , isLayer(hasShadow && !clearsOutsideItsSource(painter.state.blendMode))
    {
        if (isLayer)
        {
            canvas.beginLayer(area);
        }
        else if (hasShadow)
        {
            canvas.save();
            canvas.clearShadow();
        }
    }

    ~ShadowGroup()
    {
        if (isLayer)
            canvas.endLayer();
        else if (hasShadow)
            canvas.restore();
    }

    ShadowGroup(const ShadowGroup&) = delete;
    ShadowGroup& operator=(const ShadowGroup&) = delete;

    CanvasGPU::ComputeColorCanvas& canvas;
    bool hasShadow;
    bool isLayer;
};

CanvasPainter::CanvasPainter(Component& owner)
    : layer(owner)
{
    layer.canvasPainter = this;
}

CanvasPainter::~CanvasPainter()
{
    forgetDrawnLayers();
}

void CanvasPainter::forgetDrawnLayers()
{
    for (auto* drawn: drawnLayers)
        drawn->drawnBy.removeAllMatches(this);

    drawnLayers.clear();
}

void CanvasPainter::drawnLayerChanged()
{
    outdated = true;
    layer.owner.canvasOutdated();
}

void CanvasPainter::drawnLayerDeleted(const Layer& deleted)
{
    drawnLayers.removeAllMatches(&deleted);
    drawnLayerChanged();
}

bool CanvasPainter::setPixelPhase(Point newPhase)
{
    if (phase.x == newPhase.x && phase.y == newPhase.y)
        return false;

    phase = newPhase;
    return true;
}

bool CanvasPainter::ensureCanvas()
{
    if (!layer.ensureTexture(scale, phase))
    {
        dropCanvas();
        return false;
    }

    auto width = layer.contentWidth;
    auto height = layer.contentHeight;

    if (canvas.has_value() && canvasWidth == width && canvasHeight == height)
        return true;

    dropCanvas();
    canvas.emplace(width, height, CanvasGPU::Backend::device);
    canvasWidth = width;
    canvasHeight = height;

    return true;
}

void CanvasPainter::dropCanvas()
{
    canvas.reset();
    texturesInUse.clear();
}

void CanvasPainter::begin(const Rect& bounds,
                          float scaleToUse,
                          Text::GlyphEngine engine)
{
    forgetDrawnLayers();
    outdated = false;
    scale = scaleToUse;
    layer.bounds = bounds;
    layer.renderedGlyphEngine = engine;
    layer.contentChanged();

    if (ensureCanvas())
        clear();

    saveState();
}

void CanvasPainter::end()
{
    while (!savedStates.empty())
    {
        if (!layerStarts.empty() && layerStarts.back() == savedStates.size())
            endTransparencyLayer();

        restoreState();
    }
}

void CanvasPainter::clear()
{
    canvas->setBlendMode(Canvas::BlendMode::clear);
    canvas->fillRect({0.0, 0.0, (double) canvasWidth, (double) canvasHeight});
    canvas->setBlendMode(Canvas::BlendMode::normal);
}

bool CanvasPainter::needsShowing() const
{
    return canvas.has_value() && layer.dirty;
}

void CanvasPainter::showIn(GPU::Frame& frame)
{
    {
        auto redirect = GPU::Frame::Redirect {frame, layer.getTexture(), scale};
        canvas->drawInto(frame);
    }

    texturesInUse.clear();
    layer.markRendered();
}

Point CanvasPainter::addTransform(const GPUWidgets::AffineTransform& transform,
                                  Point origin)
{
    auto added = withExactQuarterTurn(toCanvasTransform(transform));
    auto placed = state.transform.value_or(Canvas::Transform {})
                      .after(translation(origin))
                      .after(added);

    if (!isInvertible(transform) || !isWithinReach(placed))
    {
        state.clipOutline.emplace();

        if (canvas.has_value())
            canvas->clip({});

        return {};
    }

    auto isTranslation =
        placed.a == 1.0 && placed.b == 0.0 && placed.c == 0.0 && placed.d == 1.0;

    if (isTranslation)
    {
        state.transform.reset();
        return {(float) placed.tx, (float) placed.ty};
    }

    state.transform = placed;
    return {};
}

bool CanvasPainter::isRefusedUnderTransform(std::string_view call)
{
    if (!isTransformed())
        return false;

    reportUnsupported(Strings::concat(call, " under a rotation, scale or shear"));
    return true;
}

void CanvasPainter::narrowClipOutline(const Rect& rect)
{
    if (!isTransformed())
        return;

    auto area = toCanvasRect(rect);

    if (!state.clipOutline.has_value())
        state.clipOutline = outlineOf(toCanvasRect(layer.bounds));

    state.clipOutline = Canvas::isFinite(area) && !isEmpty(area)
                            ? cutTo(*state.clipOutline, area, *state.transform)
                            : Vector<Canvas::Point> {};
}

Rect CanvasPainter::getClipBounds(const Rect& uprightClip, Point origin) const
{
    if (uprightClip.isEmpty())
        return {};

    auto upright = toCanvasRect(uprightClip);
    auto outline = state.clipOutline.has_value()
                       ? cutTo(*state.clipOutline, upright, {})
                       : outlineOf(upright);

    if (outline.empty())
        return {};

    auto toCurrent = inverseOf(state.transform.value_or(Canvas::Transform {}));
    auto bounds = boundsOf(outline, toCurrent);

    return {(float) (bounds.x - origin.x),
            (float) (bounds.y - origin.y),
            (float) bounds.width,
            (float) bounds.height};
}

void CanvasPainter::fillClip(const Rect& uprightClip, const Color& colour)
{
    auto transform = std::exchange(state.transform, std::nullopt);
    fillRect(uprightClip, colour);
    state.transform = transform;
}

Canvas::Path CanvasPainter::toCanvasOutline(const Rect& rect) const
{
    auto path = Canvas::Path {};

    if (!isTransformed())
    {
        path.addRect(toCanvas(rect));
        return path;
    }

    path.addRect(toCanvasRect(rect));
    return Canvas::transformed(path, pointsToCanvas());
}

Canvas::Rect CanvasPainter::toCanvas(const Rect& rect) const
{
    if (isTransformed())
        return boundsOf(toCanvasRect(rect), pointsToCanvas());

    auto width = (double) rect.w * scale;
    auto height = (double) rect.h * scale;
    auto left = (double) rect.x * scale + phase.x;
    auto top = (double) rect.y * scale + phase.y;

    return {left, canvasHeight - top - height, width, height};
}

Canvas::Transform CanvasPainter::pointsToCanvas() const
{
    auto untransformed = Canvas::Transform {
        scale, 0.0, 0.0, -scale, phase.x, (double) canvasHeight - phase.y};

    return isTransformed() ? untransformed.after(*state.transform) : untransformed;
}

Canvas::Transform CanvasPainter::pointsToPixels() const
{
    auto untransformed =
        Canvas::Transform {scale, 0.0, 0.0, scale, phase.x, phase.y};

    return isTransformed() ? untransformed.after(*state.transform) : untransformed;
}

Canvas::Path CanvasPainter::toCanvasWithin(const RoundedRect& shape,
                                           const Rect& area) const
{
    auto toCanvas = pointsToCanvas();
    auto path = Canvas::Path {};

    for (const auto& outline:
         Canvas::flatten(Canvas::transformed(pathOf(shape), toCanvas)))
    {
        auto part = cutTo(outline, toCanvasRect(area), toCanvas);

        for (auto i = 0; i < part.size(); ++i)
        {
            if (i == 0)
                path.moveTo(part[i]);
            else
                path.lineTo(part[i]);
        }

        path.close();
    }

    return path;
}

Canvas::Path CanvasPainter::toCanvas(const PathShape& shape, Point origin) const
{
    auto placed = pointsToCanvas().after(translation(origin));

    return Canvas::transformed(toCanvasPath(shape.path), placed);
}

void CanvasPainter::fill(const Canvas::Path& canvasPath,
                         const Color& colour,
                         Canvas::FillRule rule)
{
    if (state.gradient == nullptr || state.gradient->isFlat)
    {
        setFlatColour(colour);
        canvas->fill(canvasPath, rule);
        return;
    }

    auto reach = getReach(canvasPath);
    auto group = ShadowGroup {*this, reach};
    canvas->save();
    canvas->clip(canvasPath, rule);
    drawGradient(reach);
    canvas->restore();
}

Canvas::Rect CanvasPainter::getDrawnArea() const
{
    auto reach = state.shadowReach + state.layersReach;

    return {-reach, -reach, canvasWidth + reach * 2.0, canvasHeight + reach * 2.0};
}

Canvas::Rect CanvasPainter::getReach(const Canvas::Path& canvasPath) const
{
    auto whole = getDrawnArea();

    if (!Canvas::isFinite(canvasPath))
        return whole;

    auto wholeRight = whole.x + whole.width;
    auto wholeTop = whole.y + whole.height;
    auto left = wholeRight;
    auto bottom = wholeTop;
    auto right = whole.x;
    auto top = whole.y;

    for (const auto& element: canvasPath.getElements())
    {
        for (auto i = 0; i < pointCountOf(element.verb); ++i)
        {
            auto point = element.points[(std::size_t) i];
            left = std::min(left, point.x);
            bottom = std::min(bottom, point.y);
            right = std::max(right, point.x);
            top = std::max(top, point.y);
        }
    }

    left = std::max(left, whole.x);
    bottom = std::max(bottom, whole.y);

    return {left,
            bottom,
            std::max(0.0, std::min(right, wholeRight) - left),
            std::max(0.0, std::min(top, wholeTop) - bottom)};
}

void CanvasPainter::setFlatColour(const Color& colour)
{
    const auto& ink =
        state.gradient == nullptr ? colour : state.gradient->flatColour;
    canvas->setFillColor(ink.r, ink.g, ink.b, ink.a);
}

void CanvasPainter::setGradient(const Gradient& gradient, Point origin)
{
    auto placed = PlacedGradient {};
    auto& toDraw = placed.gradient;
    toDraw.kind = gradient.kind;
    toDraw.stops = toCanvasStops(gradient.stops);
    toDraw.start = {gradient.start.x, gradient.start.y};
    toDraw.end = {gradient.end.x, gradient.end.y};
    toDraw.radius = std::abs((double) gradient.radius);
    toDraw.toCanvas = pointsToCanvas()
                          .after(translation(origin))
                          .after(toCanvasTransform(gradient.transform));

    auto canDraw = false;

    if (gradient.spread == GradientSpread::Pad)
    {
        canDraw = isDrawable(toDraw);
        placed.flatColour = lastColourOf(gradient.stops);
        placed.isFlat = !canDraw;
    }
    else
    {
        canDraw = isFinite(toDraw);
        placed.repeated.emplace(toDraw, gradient.spread == GradientSpread::Reflect);
        placed.flatColour = placed.repeated->getAverageColour();
        placed.isFlat = !canDraw || placed.repeated->isShorterThanAPixel();
    }

    if (!canDraw)
        reportFlatGradient();

    state.gradient = std::make_shared<const PlacedGradient>(placed);
}

void CanvasPainter::clearGradient()
{
    state.gradient.reset();
}

// Whether the canvas takes its length and position: it draws nothing for one too
// long or too far along, and says so for neither.
bool CanvasPainter::isDrawable(const CanvasGradient& gradient) const
{
    auto fits = [](double length)
    {
        return Canvas::GradientRamp::cellCountFor(length)
               <= Canvas::largestGradientCells;
    };

    if (!isFinite(gradient))
        return false;

    if (gradient.kind == Gradient::Kind::Radial)
    {
        auto field = Canvas::RadialField {
            gradient.start, 0.0, gradient.start, gradient.radius, gradient.toCanvas};

        return !field.isEmpty() && fits(field.length());
    }

    constexpr auto farthestCell = (double) (1 << 26);

    auto field =
        Canvas::LinearField {gradient.start, gradient.end, gradient.toCanvas};
    auto cells = Canvas::GradientRamp::cellCountFor(field.length());

    auto isWithinReach = [&](double x, double y)
    { return std::abs(field.at({x, y})) * cells < farthestCell; };

    return fits(field.length()) && isWithinReach(0.0, 0.0)
           && isWithinReach(canvasWidth, 0.0) && isWithinReach(0.0, canvasHeight)
           && isWithinReach(canvasWidth, canvasHeight);
}

bool CanvasPainter::drawExtended(const CanvasGradient& gradient)
{
    constexpr auto pastBothEnds =
        Canvas::GradientExtent {.beforeStart = true, .afterEnd = true};

    if (gradient.kind == Gradient::Kind::Radial)
        return canvas->drawRadialGradient(gradient.stops,
                                          gradient.start,
                                          0.0,
                                          gradient.start,
                                          gradient.radius,
                                          pastBothEnds,
                                          gradient.toCanvas);

    return canvas->drawLinearGradient(gradient.stops,
                                      gradient.start,
                                      gradient.end,
                                      pastBothEnds,
                                      gradient.toCanvas);
}

void CanvasPainter::drawGradient(const Canvas::Rect& area)
{
    if (!(area.width > 0.0) || !(area.height > 0.0))
        return;

    const auto& [gradient, repeated, flatColour, isFlat] = *state.gradient;
    auto isDrawn = false;

    if (!repeated.has_value())
        isDrawn = drawExtended(gradient);
    else if (auto unrolled = repeated->over(area))
        isDrawn = drawExtended(*unrolled);

    if (isDrawn)
        return;

    setFlatColour(flatColour);
    canvas->fillRect(getDrawnArea());

    const auto& map = gradient.toCanvas;
    auto reach = gradient.radius
                 * std::max(std::hypot(map.a, map.b), std::hypot(map.c, map.d));
    auto isSmallerThanAPixel =
        gradient.kind == Gradient::Kind::Radial && reach < 0.5;

    if (!isSmallerThanAPixel)
        reportFlatGradient();
}

void CanvasPainter::reportFlatGradient()
{
    if (reportedCalls.claim("a flat gradient"))
        LOG("eacp: a gradient too long, too squashed or not finite is drawn in one "
            "colour in a component painted on a canvas");
}

void CanvasPainter::fillPath(const PathShape& shape,
                             Point origin,
                             const Color& colour)
{
    if (canvas.has_value() && !shape.path.isEmpty())
        fill(toCanvas(shape, origin), colour, toCanvasFillRule(shape.fillRule));
}

float CanvasPainter::drawText(Text::TextRenderer& text,
                              std::string_view textToDraw,
                              Point baselineLeft,
                              const Font& font,
                              const Color& colour)
{
    if (!canvas.has_value() || isRefusedUnderTransform("drawText"))
        return text.measure(textToDraw, font);

    glyphs.clear();
    auto advance = text.layoutInto(glyphs, textToDraw, baselineLeft, font);
    auto group = ShadowGroup {*this, keepDrawableGlyphs()};

    auto drawRun = [&](const std::shared_ptr<const GPU::Texture>& atlas,
                       Text::GlyphFormat format,
                       Span<const Text::GlyphMask> masks)
    { drawGlyphs(atlas, format, masks, colour); };

    text.drawMasks(glyphs, colour, {phase.x / scale, phase.y / scale}, drawRun);

    return advance;
}

Canvas::Rect CanvasPainter::keepDrawableGlyphs()
{
    // A snapped glyph's distance from its layout, and more.
    constexpr auto snap = 2.f;

    auto kept = 0;
    auto reach = snap + (float) (state.shadowReach + state.layersReach);
    auto width = (float) canvasWidth;
    auto height = (float) canvasHeight;
    auto leftmost = width + reach;
    auto topmost = height + reach;
    auto rightmost = -reach;
    auto lowest = -reach;

    for (const auto& glyph: glyphs)
    {
        const auto& area = glyph.destination;
        auto left = area.x * scale + phase.x;
        auto top = area.y * scale + phase.y;
        auto right = left + area.w * scale;
        auto bottom = top + area.h * scale;
        auto isInReach = left < width + reach && top < height + reach
                         && right > -reach && bottom > -reach;

        if (!isInReach)
            continue;

        leftmost = std::min(leftmost, left);
        topmost = std::min(topmost, top);
        rightmost = std::max(rightmost, right);
        lowest = std::max(lowest, bottom);
        glyphs[kept++] = glyph;
    }

    glyphs.resize(kept);

    if (kept == 0)
        return {};

    return {leftmost - snap,
            canvasHeight - lowest - snap,
            rightmost - leftmost + snap * 2.f,
            lowest - topmost + snap * 2.f};
}

void CanvasPainter::drawGlyphs(const std::shared_ptr<const GPU::Texture>& atlas,
                               Text::GlyphFormat format,
                               Span<const Text::GlyphMask> masks,
                               const Color& colour)
{
    placements.clear();

    for (const auto& mask: masks)
        placements.add({mask.sourceLeft,
                        mask.sourceTop,
                        mask.width,
                        mask.height,
                        mask.left,
                        mask.top});

    auto drawInColour = [&]
    {
        canvas->setFillColor(colour.r, colour.g, colour.b, colour.a);
        return canvas->fillMasks(*atlas, placements);
    };
    auto drawAsTheyAre = [&]
    {
        canvas->setAlpha(colour.a);
        auto isDrawn = canvas->drawTexels(*atlas, placements);
        canvas->setAlpha(1.0);
        return isDrawn;
    };
    auto isDrawn =
        format == Text::GlyphFormat::Color ? drawAsTheyAre() : drawInColour();

    if (isDrawn)
        texturesInUse.addIfNotThere(atlas);
    else
        reportUnsupported("drawText");
}

void CanvasPainter::drawImage(const ImageRef& image,
                              const Rect& source,
                              const Rect& destination,
                              const RoundedRect& corners,
                              const ImageStyle& style)
{
    if (!canvas.has_value())
        return;

    const auto& [tint, mix, opacity] = style;
    auto sampled = CanvasGPU::SampledImage {
        .source = toCanvasRect(source),
        .destination = {(double) destination.x * scale + phase.x,
                        (double) destination.y * scale + phase.y,
                        (double) destination.w * scale,
                        (double) destination.h * scale},
        .tint = {tint.r, tint.g, tint.b, tint.a * opacity},
        .mix = {mix.r, mix.g, mix.b, mix.a},
        .texelAlpha = CanvasGPU::TexelAlpha::straight,
        .transform = {},
        .hasSmoothEdges = true};

    if (isTransformed())
    {
        sampled.destination = toCanvasRect(destination);
        sampled.transform = pointsToPixels();
    }

    auto isDrawn = false;

    if (corners.isRounded())
    {
        auto isAlongAxes = !isTransformed() || keepsSidesAlongAxes(*state.transform);
        auto cut = isAlongAxes
                       ? Canvas::transformed(pathOf(corners), pointsToCanvas())
                       : toCanvasWithin(corners, destination);
        sampled.hasSmoothEdges = isAlongAxes;

        auto group = ShadowGroup {*this, toCanvas(destination)};
        canvas->save();
        canvas->clip(cut);
        isDrawn = canvas->drawSampled(image->texture, sampled);
        canvas->restore();
    }
    else
    {
        isDrawn = canvas->drawSampled(image->texture, sampled);
    }

    if (isDrawn)
        texturesInUse.addIfNotThere({image, &image->texture});
    else
        reportUnsupported("drawImage");
}

void CanvasPainter::drawLayer(const Layer& drawn, const Rect& destination)
{
    if (drawnLayers.addIfNotThere(&drawn))
        drawn.drawnBy.add(this);

    if (!canvas.has_value() || drawn.isEmpty() || destination.w <= 0.f
        || destination.h <= 0.f || drawn.getOpacity() <= 0.f)
        return;

    auto sampled = CanvasGPU::SampledImage {
        .source = toCanvasRect(drawn.getContentArea()),
        .destination = {},
        .tint = {1.f, 1.f, 1.f, drawn.getOpacity()},
        .mix = {0.f, 0.f, 0.f, 0.f},
        .texelAlpha = drawn.opaque ? CanvasGPU::TexelAlpha::opaque
                                   : CanvasGPU::TexelAlpha::premultiplied,
        .transform = {},
        .hasSmoothEdges = true};

    if (!isTransformed() && isUpright(drawn.getTransform()))
    {
        auto onCanvas = Rect {destination.x + phase.x / scale,
                              destination.y + phase.y / scale,
                              destination.w,
                              destination.h};
        auto [content, transform] = drawn.getPlacement(onCanvas, scale);
        sampled.destination = {((double) content.x + transform.tx) * scale,
                               ((double) content.y + transform.ty) * scale,
                               (double) content.w * transform.a * scale,
                               (double) content.h * transform.d * scale};
    }
    else
    {
        sampled.destination = toCanvasRect(drawn.getContentBounds());
        sampled.transform = pointsToPixels()
                                .after(translation({destination.x, destination.y}))
                                .after(toCanvasTransform(drawn.getTransform()));
    }

    if (canvas->drawSampled(*drawn.texture, sampled))
        texturesInUse.addIfNotThere(drawn.texture);
    else
        reportUnsupported("drawLayer");
}

void CanvasPainter::setBlendMode(BlendMode mode)
{
    state.blendMode = mode;

    if (canvas.has_value())
        canvas->setBlendMode((Canvas::BlendMode) mode);
}

void CanvasPainter::setShadow(const Color& colour, Point offset, float blur)
{
    clearShadow();

    auto isFinite =
        std::isfinite(offset.x) && std::isfinite(offset.y) && std::isfinite(blur);

    if (!canvas.has_value() || !isFinite || !(colour.a > 0.f))
        return;

    auto right = (double) offset.x * scale;
    auto down = (double) offset.y * scale;
    auto blurInPixels = std::max(0.0, (double) blur * scale);
    auto reach = std::ceil(std::max(std::abs(right), std::abs(down)))
                 + std::ceil(blurInPixels) + shadowRounding;

    if (!canCastOver(reach, "setShadow"))
        return;

    state.shadowReach = reach;
    canvas->setShadow(
        {right, -down}, blurInPixels, colour.r, colour.g, colour.b, colour.a);
}

bool CanvasPainter::canCastOver(double reach, std::string_view call)
{
    auto widest =
        std::max(canvasWidth, canvasHeight) + (state.layersReach + reach) * 2.0;

    if (widest <= CanvasGPU::ComputeCanvas::largestWidth)
        return true;

    if (reportedCalls.claim(Strings::concat("a far ", call)))
        LOG("eacp: Graphics::",
            call,
            " with an offset, blur or size too large to cast gives no shadow in a "
            "component painted on a canvas");

    return false;
}

void CanvasPainter::clearShadow()
{
    state.shadowReach = 0.0;

    if (canvas.has_value())
        canvas->clearShadow();
}

bool CanvasPainter::hasShadow() const
{
    return canvas.has_value() && canvas->hasShadow();
}

void CanvasPainter::fillRoundedRect(const RoundedRect& shape, const Color& colour)
{
    if (!shape.isRounded())
        fillRect(shape.rect, colour);
    else if (canvas.has_value())
        fill(Canvas::transformed(pathOf(shape), pointsToCanvas()), colour);
}

void CanvasPainter::drawBorder(const RoundedRect& shape,
                               const BorderWidths& widths,
                               const Color& colour)
{
    if (!canvas.has_value() || shape.isEmpty() || widths.isEmpty())
        return;

    auto drawn = BorderWidths {std::max(0.f, widths.left),
                               std::max(0.f, widths.top),
                               std::max(0.f, widths.right),
                               std::max(0.f, widths.bottom)};

    if (drawn.left + drawn.right >= shape.rect.w
        || drawn.top + drawn.bottom >= shape.rect.h)
    {
        fillRoundedRect(shape, colour);
        return;
    }

    auto hole = holeInside(shape, drawn);
    auto path = Canvas::Path {};

    if (!hole.reachesPastBorder)
    {
        path = pathOf(shape);
        addRoundedRect(path, hole.rect, hole.corners);
        fill(Canvas::transformed(path, pointsToCanvas()), colour);
        return;
    }

    auto narrowest =
        isTransformed() ? narrowestScaleOf(*state.transform) * scale : scale;
    auto pixel = 1.0 / narrowest;
    path.addRect({shape.rect.x - pixel,
                  shape.rect.y - pixel,
                  shape.rect.w + pixel * 2.0,
                  shape.rect.h + pixel * 2.0});
    addRoundedRect(path, hole.rect, hole.corners);

    auto group = ShadowGroup {*this, toCanvas(shape.rect)};
    saveState();
    reduceClip(shape);
    fill(Canvas::transformed(path, pointsToCanvas()), colour);
    restoreState();
}

void CanvasPainter::drawLine(Point a, Point b, float thickness, const Color& colour)
{
    auto alongX = (double) b.x - a.x;
    auto alongY = (double) b.y - a.y;
    auto length = std::hypot(alongX, alongY);

    if (!canvas.has_value() || !(thickness > 0.f) || !(length > 0.0))
        return;

    auto turn = Canvas::Transform {alongX / length,
                                   alongY / length,
                                   -alongY / length,
                                   alongX / length,
                                   a.x,
                                   a.y};

    auto line = RoundedRect {{0.f, thickness * -0.5f, (float) length, thickness},
                             CornerRadii::all(thickness * 0.5f)};

    fill(Canvas::transformed(pathOf(line), pointsToCanvas().after(turn)), colour);
}

void CanvasPainter::drawShadow(const ShadowShape& shadow, const Color& colour)
{
    auto spread = spreadBox(shadow);
    auto isPlaced = isFinite(shadow) && Canvas::isFinite(toCanvasRect(spread.rect));
    auto castsAny = shadow.inset || !spread.isEmpty();

    if (!canvas.has_value() || !isPlaced || !castsAny || !(shadow.box.w > 0.f)
        || !(shadow.box.h > 0.f))
        return;

    auto toPixels = pointsToPixels();
    auto blurScale = (double) scale;

    if (isTransformed())
        blurScale *= std::sqrt(std::abs(determinantOf(*state.transform)));

    auto inPixels = [&](const RoundedRect& shape)
    {
        auto scaled = [&](float radius) { return radius * scale; };
        auto radii = fittedRadii(shape);
        const auto& rect = shape.rect;

        if (isTransformed())
            return PixelRoundedRect {
                toCanvasRect(rect), CornerEllipses::circular(radii), toPixels};

        return PixelRoundedRect {
            {(double) rect.x * scale + phase.x,
             (double) rect.y * scale + phase.y,
             (double) rect.w * scale,
             (double) rect.h * scale},
            CornerEllipses::circular({scaled(radii.topLeft),
                                      scaled(radii.topRight),
                                      scaled(radii.bottomRight),
                                      scaled(radii.bottomLeft)})};
    };

    auto box = inPixels({shadow.box, shadow.radii});
    auto blurred = inPixels(spread);
    auto blur = std::round(std::max(0.0, shadow.blurRadius * blurScale));
    auto shown = shadow.inset
                     ? boundsOf(box.rect, box.toPixels)
                     : grownBy(boundsOf(blurred.rect, blurred.toPixels), blur + 1.0);
    auto reachable = grownBy({0.0, 0.0, (double) canvasWidth, (double) canvasHeight},
                             state.layersReach);
    auto area = snappedOut(Canvas::intersectClipRects(shown, reachable));

    if (isEmpty(area))
        return;

    auto caster = casterOf(blurred, grownBy(area, blur + 1.0), shadow.inset);

    // Out of the area, so that only its shadow shows.
    auto aside = std::ceil(rightOf(area) - caster.bounds.x) + 1.0;
    auto isStorable = caster.bounds.width * caster.bounds.height
                      <= (double) CanvasGPU::ComputeCanvas::largestPixels;
    auto reach = isStorable ? aside + blur + shadowRounding
                            : (double) CanvasGPU::ComputeCanvas::largestWidth;

    if (!canCastOver(reach, "drawShadow"))
        return;

    auto upright =
        Canvas::Transform {1.0, 0.0, 0.0, -1.0, 0.0, (double) canvasHeight};
    auto moved = upright;
    moved.tx = aside;

    auto areaOnCanvas = Canvas::Rect {
        area.x, canvasHeight - bottomOf(area), area.width, area.height};
    auto areaPath = Canvas::Path {};
    areaPath.addRect(areaOnCanvas);

    saveState();
    clearShadow();
    canvas->clip(areaPath);

    // A layer clears its whole area in such a mode, not only under the shadow.
    auto takesGradient = state.gradient != nullptr && !state.gradient->isFlat
                         && !clearsOutsideItsSource(state.blendMode);

    if (takesGradient)
        canvas->beginLayer(areaOnCanvas);

    canvas->save();
    canvas->clip(Canvas::transformed(sideShadowed(box, area, shadow.inset), upright),
                 Canvas::FillRule::evenOdd);

    const auto& ink =
        state.gradient == nullptr ? colour : state.gradient->flatColour;
    auto shade = takesGradient ? Color::black() : ink;

    canvas->setFillColor(0.0, 0.0, 0.0, 1.0);
    canvas->setShadow({-aside, 0.0}, blur, shade.r, shade.g, shade.b, shade.a);
    canvas->fill(Canvas::transformed(caster.path, moved), Canvas::FillRule::evenOdd);
    canvas->restore();

    if (takesGradient)
    {
        canvas->setBlendMode(Canvas::BlendMode::sourceIn);
        drawGradient(areaOnCanvas);
        canvas->endLayer();
    }

    restoreState();
}

void CanvasPainter::reduceClip(const Rect& rect)
{
    narrowClipOutline(rect);

    if (!canvas.has_value())
        return;

    if (isTransformed())
    {
        canvas->clip(rect.isEmpty() ? Canvas::Path {} : toCanvasOutline(rect));
        return;
    }

    auto left = std::floor(rect.x * scale + phase.x);
    auto top = std::floor(rect.y * scale + phase.y);
    auto right = std::ceil(rect.x * scale + phase.x + rect.w * scale);
    auto bottom = std::ceil(rect.y * scale + phase.y + rect.h * scale);
    auto path = Canvas::Path {};

    if (!rect.isEmpty())
        path.addRect({left, canvasHeight - bottom, right - left, bottom - top});

    canvas->clip(path);
}

void CanvasPainter::reduceClip(const RoundedRect& shape)
{
    if (!shape.isRounded())
    {
        reduceClip(shape.rect);
        return;
    }

    narrowClipOutline(shape.rect);

    if (canvas.has_value())
        canvas->clip(Canvas::transformed(pathOf(shape), pointsToCanvas()));
}

void CanvasPainter::reduceClip(const PathShape& shape, Point origin)
{
    if (isTransformed())
    {
        auto box = getClipBox(shape, origin);
        narrowClipOutline({box.x + origin.x, box.y + origin.y, box.w, box.h});
    }

    if (canvas.has_value())
        canvas->clip(toCanvas(shape, origin), toCanvasFillRule(shape.fillRule));
}

Rect CanvasPainter::getClipBox(const PathShape& shape, Point origin) const
{
    if (shape.path.isEmpty() || !shape.path.isFinite() || !(scale > 0.f))
        return {};

    if (isTransformed())
        return shape.path.getBounds();

    struct Range
    {
        float start = 0.f;
        float length = 0.f;
    };

    // Cut just outside the canvas, which keeps a huge path's bounds finite.
    auto snapped = [&](double from, double to, double offset, double side)
    {
        auto outside = std::ceil(side * scale) + 1.0;
        auto start = std::clamp(std::floor(from * scale + offset), -1.0, outside);
        auto end = std::clamp(std::ceil(to * scale + offset), -1.0, outside);

        return Range {(float) ((start - offset) / scale),
                      (float) ((end - start) / scale)};
    };

    auto bounds = shape.path.getBounds();
    auto across = snapped(bounds.x,
                          bounds.right(),
                          (double) origin.x * scale + phase.x,
                          layer.bounds.w);
    auto down = snapped(bounds.y,
                        bounds.bottom(),
                        (double) origin.y * scale + phase.y,
                        layer.bounds.h);

    return {across.start, down.start, across.length, down.length};
}

void CanvasPainter::fillRect(const Rect& rect, const Color& colour)
{
    auto hasArea = rect.w > 0.f && rect.h > 0.f;

    if (!canvas.has_value() || !hasArea)
        return;

    if (state.gradient != nullptr || isTransformed())
    {
        fill(toCanvasOutline(rect), colour);
        return;
    }

    setFlatColour(colour);
    canvas->fillRect(toCanvas(rect));
}

void CanvasPainter::saveState()
{
    savedStates.add(state);

    if (canvas.has_value())
        canvas->save();
}

void CanvasPainter::restoreState()
{
    state = savedStates.back();
    savedStates.erase(savedStates.end() - 1);

    if (canvas.has_value())
        canvas->restore();
}

void CanvasPainter::beginTransparencyLayer(float opacity)
{
    openTransparencyLayer(opacity);

    if (canvas.has_value())
        canvas->beginLayer();
}

void CanvasPainter::beginTransparencyLayer(const Rect& bounds, float opacity)
{
    openTransparencyLayer(opacity);

    if (canvas.has_value())
        canvas->beginLayer(toCanvas(bounds));

    reduceClip(bounds);
}

void CanvasPainter::openTransparencyLayer(float opacity)
{
    layerStarts.add(savedStates.size());
    state.layersReach += state.shadowReach;
    state.shadowReach = 0.0;
    state.blendMode = BlendMode::normal;

    if (canvas.has_value())
        canvas->setAlpha(opacity);
}

void CanvasPainter::endTransparencyLayer()
{
    layerStarts.erase(layerStarts.end() - 1);

    if (canvas.has_value())
        canvas->endLayer();
}

void CanvasPainter::reportUnsupported(std::string_view call)
{
    if (reportedCalls.claim(call))
        LOG("eacp: Graphics::",
            call,
            " is not supported in a component painted on a canvas and draws "
            "nothing");
}
} // namespace eacp::UI
