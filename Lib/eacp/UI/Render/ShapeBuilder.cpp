#include "ShapeBuilder.h"

#include "DrawList.h"
#include "GradientShader.h"

#include <algorithm>
#include <cmath>

namespace eacp::UI
{
namespace
{
Point normalized(Point value)
{
    auto length = std::sqrt(value.x * value.x + value.y * value.y);

    if (length <= 0.f)
        return {1.f, 0.f};

    return {value.x / length, value.y / length};
}
} // namespace

ShapeBuilder::ShapeBuilder(Vector<ShapeInstance>& targetToUse,
                           int transformSlotToUse,
                           float minimumSizeToUse)
    : target(targetToUse)
    , transformSlot((float) transformSlotToUse)
{
    setMinimumSize(minimumSizeToUse);
}

void ShapeBuilder::setMinimumSize(float pointsOnScreen)
{
    minimumSize = pointsOnScreen > 0.f ? pointsOnScreen : 0.f;
}

Rect ShapeBuilder::unmaskedUV()
{
    return {0.f, 0.f, -1.f, -1.f};
}

void ShapeBuilder::add(ShapeInstance& instance)
{
    instance.space[0] = transformSlot;
    instance.space[1] = minimumSize;
    target.add(instance);
}

void ShapeBuilder::addShape(Point origin,
                            Point edgeX,
                            Point edgeY,
                            Point halfSize,
                            const Color& color,
                            const CornerRadii& radii,
                            const BorderWidths& borders,
                            const GradientFill& gradient)
{
    if (halfSize.x <= 0.f || halfSize.y <= 0.f || color.a <= 0.f)
        return;

    // Radii past what a side can hold are not rounder corners, they are a
    // different shape -- and the field would fold through itself drawing it.
    // One radius for all four comes out clamped to half the shorter side.
    auto fitted =
        fittedRadii({{0.f, 0.f, halfSize.x * 2.f, halfSize.y * 2.f}, radii});

    auto widths = BorderWidths {std::max(0.f, borders.left),
                                std::max(0.f, borders.top),
                                std::max(0.f, borders.right),
                                std::max(0.f, borders.bottom)};

    // Widths that meet across the box leave no inside to cut out, so what is
    // left is the box itself -- drawn as the fill it is, rather than as a ring
    // around an inside of no size whose edge the ramp would still find.
    auto swallowed = widths.left + widths.right >= halfSize.x * 2.f
                     || widths.top + widths.bottom >= halfSize.y * 2.f;

    auto isBorder = !widths.isEmpty() && !swallowed;

    auto instance = ShapeInstance {};

    instance.origin[0] = origin.x;
    instance.origin[1] = origin.y;
    instance.edgeX[0] = edgeX.x;
    instance.edgeX[1] = edgeX.y;
    instance.edgeY[0] = edgeY.x;
    instance.edgeY[1] = edgeY.y;

    instance.halfSize[0] = halfSize.x;
    instance.halfSize[1] = halfSize.y;
    instance.halfExtent[0] = halfSize.x + antialiasMargin;
    instance.halfExtent[1] = halfSize.y + antialiasMargin;

    setColor(instance, color);
    setRadii(instance, fitted);

    if (isBorder)
    {
        instance.borders[0] = widths.left;
        instance.borders[1] = widths.top;
        instance.borders[2] = widths.right;
        instance.borders[3] = widths.bottom;
        instance.flags[2] = 1.f;
    }

    // Nothing masks a distance-field shape, so it reads the atlas's opaque
    // texel and its own coverage survives untouched.
    setMask(instance, unmaskedUV());
    setGradient(instance, gradient);

    add(instance);
}

void ShapeBuilder::setColor(ShapeInstance& instance, const Color& color)
{
    instance.color[0] = color.r;
    instance.color[1] = color.g;
    instance.color[2] = color.b;
    instance.color[3] = color.a;
}

void ShapeBuilder::setMask(ShapeInstance& instance, const Rect& maskUV)
{
    instance.mask[0] = maskUV.x;
    instance.mask[1] = maskUV.y;
    instance.mask[2] = maskUV.w;
    instance.mask[3] = maskUV.h;
}

void ShapeBuilder::setRadii(ShapeInstance& instance, const CornerRadii& radii)
{
    instance.radii[0] = radii.topLeft;
    instance.radii[1] = radii.topRight;
    instance.radii[2] = radii.bottomRight;
    instance.radii[3] = radii.bottomLeft;
}

void ShapeBuilder::setGradient(ShapeInstance& instance, const GradientFill& gradient)
{
    instance.flags[3] =
        packGradient(gradient, instance.gradient, instance.gradientRamp);
}

void ShapeBuilder::fillMask(const Rect& rect,
                            const Color& color,
                            const Rect& maskUV,
                            const GradientFill& gradient)
{
    if (rect.w <= 0.f || rect.h <= 0.f || color.a <= 0.f)
        return;

    auto instance = ShapeInstance {};

    // The quad is the mask's own footprint exactly - no margin, since the soft
    // edge is already in the coverage rather than something the field adds.
    instance.origin[0] = rect.x;
    instance.origin[1] = rect.y;
    instance.edgeX[0] = rect.w;
    instance.edgeX[1] = 0.f;
    instance.edgeY[0] = 0.f;
    instance.edgeY[1] = rect.h;

    instance.halfExtent[0] = rect.w * 0.5f;
    instance.halfExtent[1] = rect.h * 0.5f;

    // A field box larger than the quad by the ramp's own width, so every
    // fragment lands well inside it and the distance term multiplies by one.
    // The mask is then the only thing deciding coverage, which is what a path
    // rasterized to the exact fraction of each pixel it covers needs.
    instance.halfSize[0] = instance.halfExtent[0] + antialiasMargin;
    instance.halfSize[1] = instance.halfExtent[1] + antialiasMargin;

    setColor(instance, color);
    setMask(instance, maskUV);
    setGradient(instance, gradient);

    add(instance);
}

void ShapeBuilder::addAxisAlignedShape(const Rect& rect,
                                       const Color& color,
                                       const CornerRadii& radii,
                                       const BorderWidths& borders,
                                       const GradientFill& gradient)
{
    auto halfSize = Point {rect.w * 0.5f, rect.h * 0.5f};
    auto grownWidth = rect.w + antialiasMargin * 2.f;
    auto grownHeight = rect.h + antialiasMargin * 2.f;

    addShape({rect.x - antialiasMargin, rect.y - antialiasMargin},
             {grownWidth, 0.f},
             {0.f, grownHeight},
             halfSize,
             color,
             radii,
             borders,
             gradient);
}

void ShapeBuilder::fillRect(const Rect& rect,
                            const Color& color,
                            float cornerRadius,
                            const GradientFill& gradient)
{
    fillRect(rect, color, CornerRadii::all(cornerRadius), gradient);
}

void ShapeBuilder::fillRect(const Rect& rect,
                            const Color& color,
                            const CornerRadii& radii,
                            const GradientFill& gradient)
{
    addAxisAlignedShape(rect, color, radii, {}, gradient);
}

void ShapeBuilder::fillShadow(const ShadowShape& shadow,
                              const Color& color,
                              const GradientFill& gradient)
{
    const auto& box = shadow.box;

    if (box.w <= 0.f || box.h <= 0.f || color.a <= 0.f)
        return;

    // Where the shadow itself falls: the box moved by the offset, and let out
    // past it by the spread -- or, inset, held in from it by the spread. A
    // spread that swallows the box leaves a sliver rather than nothing, which
    // is what an inset shadow deep enough to fill its box asks for.
    auto grow = shadow.inset ? -shadow.spread : shadow.spread;
    auto blur = std::max(0.f, shadow.blurRadius);

    auto half = Point {std::max(0.01f, box.w * 0.5f + grow),
                       std::max(0.01f, box.h * 0.5f + grow)};

    if (!shadow.inset && (box.w * 0.5f + grow <= 0.f || box.h * 0.5f + grow <= 0.f))
        return;

    // Let out with the box, so a spread rounds nothing that was square and a
    // rounded box keeps the shape of its corners however far its shadow
    // reaches. The shader reads the caster's radii back out of these.
    auto grown = [grow](float radius)
    { return radius > 0.f ? std::max(0.f, radius + grow) : 0.f; };

    const auto& radii = shadow.radii;

    auto fitted = fittedRadii({{0.f, 0.f, half.x * 2.f, half.y * 2.f},
                               {grown(radii.topLeft),
                                grown(radii.topRight),
                                grown(radii.bottomRight),
                                grown(radii.bottomLeft)}});

    auto centre = Point {box.x + box.w * 0.5f + shadow.offset.x,
                         box.y + box.h * 0.5f + shadow.offset.y};

    // The quad, centred on the shadow as every shape's quad is centred on its
    // own field: as far as the blur reaches past an outer shadow, and as far
    // as the box it is held inside for an inset one.
    auto reach = shadow.inset ? Point {box.w * 0.5f + std::abs(shadow.offset.x),
                                       box.h * 0.5f + std::abs(shadow.offset.y)}
                              : Point {half.x + blur, half.y + blur};

    auto instance = ShapeInstance {};

    instance.origin[0] = centre.x - reach.x - antialiasMargin;
    instance.origin[1] = centre.y - reach.y - antialiasMargin;
    instance.edgeX[0] = (reach.x + antialiasMargin) * 2.f;
    instance.edgeY[1] = (reach.y + antialiasMargin) * 2.f;

    instance.halfSize[0] = half.x;
    instance.halfSize[1] = half.y;
    instance.halfExtent[0] = reach.x + antialiasMargin;
    instance.halfExtent[1] = reach.y + antialiasMargin;

    setColor(instance, color);
    setRadii(instance, fitted);

    // One over twice the blur, so the ramp runs from opaque a blur inside the
    // shadow's edge to nothing a blur outside it; and the flag that chooses
    // it, which the CPU knows and the fragment stage would otherwise compare
    // for.
    instance.flags[0] = blur > 0.f ? 0.5f / blur : 0.f;
    instance.flags[1] = 1.f;

    // The box that cast it, against the shadow's own centre: where the shadow
    // is not drawn.
    instance.caster[0] = -shadow.offset.x;
    instance.caster[1] = -shadow.offset.y;
    instance.caster[2] = -grow;
    instance.caster[3] = shadow.inset ? 1.f : 0.f;

    setMask(instance, unmaskedUV());
    setGradient(instance, gradient);

    add(instance);
}

void ShapeBuilder::drawRect(const Rect& rect,
                            const Color& color,
                            float thickness,
                            float cornerRadius,
                            const GradientFill& gradient)
{
    drawRect(rect,
             color,
             BorderWidths::all(thickness),
             CornerRadii::all(cornerRadius),
             gradient);
}

void ShapeBuilder::drawRect(const Rect& rect,
                            const Color& color,
                            const BorderWidths& widths,
                            const CornerRadii& radii,
                            const GradientFill& gradient)
{
    if (widths.isEmpty())
        return;

    // Drawn inside the edges, so the outline of a rect never grows it. The field
    // is measured from the rect's own boundary, so the ring lands within it.
    addAxisAlignedShape(rect, color, radii, widths, gradient);
}

void ShapeBuilder::drawLine(Point a,
                            Point b,
                            const Color& color,
                            float thickness,
                            const GradientFill& gradient)
{
    if (thickness <= 0.f)
        return;

    auto delta = Point {b.x - a.x, b.y - a.y};
    auto length = std::sqrt(delta.x * delta.x + delta.y * delta.y);

    if (length <= 0.f)
        return;

    auto along = normalized(delta);
    auto across = Point {-along.y, along.x};

    auto halfLength = length * 0.5f;
    auto halfThickness = thickness * 0.5f;

    auto grownLength = length + antialiasMargin * 2.f;
    auto grownThickness = thickness + antialiasMargin * 2.f;

    // The grown quad's first corner: back off from the line's midpoint by half
    // the grown span along each of its own axes.
    auto midpoint = Point {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};

    auto origin = Point {midpoint.x - along.x * grownLength * 0.5f
                             - across.x * grownThickness * 0.5f,
                         midpoint.y - along.y * grownLength * 0.5f
                             - across.y * grownThickness * 0.5f};

    // A radius of half the thickness rounds the ends into caps, which is what a
    // line drawn by hand has and what a square-ended one visibly lacks.
    addShape(origin,
             {along.x * grownLength, along.y * grownLength},
             {across.x * grownThickness, across.y * grownThickness},
             {halfLength, halfThickness},
             color,
             CornerRadii::all(halfThickness),
             {},
             gradient);
}
} // namespace eacp::UI
