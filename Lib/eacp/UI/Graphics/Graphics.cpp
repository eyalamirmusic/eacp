#include "Graphics.h"

#include "../Render/Layer.h"

#include <algorithm>
#include <cmath>

namespace eacp::UI
{
Graphics::Graphics(DrawList& listToUse,
                   GradientRamps& rampsToUse,
                   Text::TextRenderer& textToUse,
                   const Rect& bounds)
    : list(listToUse)
    , ramps(rampsToUse)
    , text(textToUse)
    , recordedClip(bounds)
{
    state.clip = bounds;
    state.font = text.getFont();
}

void Graphics::setColour(const Color& colour)
{
    state.colour = colour;
}

namespace
{
// Maps the unit segment (0, 0)-(1, 0), or the unit circle, onto the gradient.
GPUWidgets::AffineTransform placementOf(const Gradient& gradient)
{
    if (gradient.kind == Gradient::Kind::Radial)
        return {gradient.radius,
                0.f,
                0.f,
                gradient.radius,
                gradient.start.x,
                gradient.start.y};

    auto alongX = gradient.end.x - gradient.start.x;
    auto alongY = gradient.end.y - gradient.start.y;

    return {alongX, alongY, -alongY, alongX, gradient.start.x, gradient.start.y};
}
} // namespace

void Graphics::setGradient(const Gradient& gradient)
{
    auto rampV = ramps.rowFor(gradient);

    if (rampV < 0.f)
    {
        clearGradient();
        return;
    }

    auto placement = placementOf(gradient)
                         .then(gradient.transform)
                         .then(GPUWidgets::AffineTransform::translation(
                             state.origin.x, state.origin.y));

    auto isDegenerate = std::abs(placement.getDeterminant()) < 1e-12f;

    if (isDegenerate)
    {
        clearGradient();
        return;
    }

    state.gradient.kind = gradient.kind == Gradient::Kind::Radial
                              ? GradientFill::Kind::Radial
                              : GradientFill::Kind::Linear;

    state.gradient.toGradientSpace = placement.inverted();
    state.gradient.spread = gradient.spread;
    state.gradient.rampV = rampV;
}

void Graphics::clearGradient()
{
    state.gradient = {};
}

Rect Graphics::toLocal(const Rect& rect) const
{
    return {rect.x + state.origin.x, rect.y + state.origin.y, rect.w, rect.h};
}

Point Graphics::toLocal(Point point) const
{
    return {point.x + state.origin.x, point.y + state.origin.y};
}

void Graphics::recordClip()
{
    if (sameRect(recordedClip, state.clip)
        && sameClipMask(recordedClipMask, state.clipMask))
        return;

    list.addClip({state.clip, state.clipMask});

    recordedClip = state.clip;
    recordedClipMask = state.clipMask;
}

void Graphics::fillAll()
{
    fillRect(getClipBounds());
}

void Graphics::fillAll(const Color& colour)
{
    setColour(colour);
    fillAll();
}

void Graphics::fillRect(const Rect& rect)
{
    fillRoundedRect(rect, 0.f);
}

void Graphics::fillRoundedRect(const Rect& rect, float cornerRadius)
{
    fillRoundedRect(rect, CornerRadii::all(cornerRadius));
}

void Graphics::fillRoundedRect(const Rect& rect, const CornerRadii& radii)
{
    recordClip();

    auto shape = ShapeDraw {};
    shape.kind = ShapeDraw::Kind::Fill;
    shape.rect = toLocal(rect);
    shape.colour = state.colour;
    shape.radii = radii;
    shape.gradient = state.gradient;

    list.addShape(shape);
}

void Graphics::drawShadow(const ShadowShape& shadow)
{
    recordClip();

    auto shape = ShapeDraw {};
    shape.kind = ShapeDraw::Kind::Shadow;
    shape.rect = toLocal(shadow.box);
    shape.colour = state.colour;
    shape.radii = shadow.radii;
    shape.shadowOffset = shadow.offset;
    shape.spread = shadow.spread;
    shape.blurRadius = shadow.blurRadius;
    shape.inset = shadow.inset;
    shape.gradient = state.gradient;

    list.addShape(shape);
}

void Graphics::drawRect(const Rect& rect, float thickness)
{
    drawRoundedRect(rect, CornerRadii {}, BorderWidths::all(thickness));
}

void Graphics::drawRect(const Rect& rect, const BorderWidths& widths)
{
    drawRoundedRect(rect, CornerRadii {}, widths);
}

void Graphics::drawRoundedRect(const Rect& rect, float cornerRadius, float thickness)
{
    drawRoundedRect(
        rect, CornerRadii::all(cornerRadius), BorderWidths::all(thickness));
}

void Graphics::drawRoundedRect(const Rect& rect,
                               const CornerRadii& radii,
                               float thickness)
{
    drawRoundedRect(rect, radii, BorderWidths::all(thickness));
}

void Graphics::drawRoundedRect(const Rect& rect,
                               const CornerRadii& radii,
                               const BorderWidths& widths)
{
    recordClip();

    auto shape = ShapeDraw {};
    shape.kind = ShapeDraw::Kind::Border;
    shape.rect = toLocal(rect);
    shape.colour = state.colour;
    shape.radii = radii;
    shape.borders = widths;
    shape.gradient = state.gradient;

    list.addShape(shape);
}

void Graphics::drawLine(Point a, Point b, float thickness)
{
    recordClip();

    auto shape = ShapeDraw {};
    shape.kind = ShapeDraw::Kind::Line;
    shape.from = toLocal(a);
    shape.to = toLocal(b);
    shape.colour = state.colour;
    shape.thickness = thickness;
    shape.gradient = state.gradient;

    list.addShape(shape);
}

void Graphics::fillPath(const PathShape& shape)
{
    if (shape.isEmpty())
        return;

    recordClip();

    auto target = toLocal(shape.getBounds());

    if (shape.isMeshed())
    {
        list.addMesh(
            shape.getMesh(), state.origin, target, state.colour, state.gradient);
        return;
    }

    auto masked = ShapeDraw {};
    masked.kind = ShapeDraw::Kind::Mask;
    masked.rect = target;
    masked.colour = state.colour;
    masked.maskUV = shape.getMaskUV();
    masked.gradient = state.gradient;

    list.addShape(masked);
}

void Graphics::drawLayer(const Layer& layer)
{
    recordClip();

    list.addLayer(layer, toLocal(layer.getBounds()));
}

void Graphics::drawImage(const ImageRef& image, const Rect& dest, float opacity)
{
    drawImage(image, dest, ImageStyle {.opacity = opacity});
}

void Graphics::drawImage(const ImageRef& image,
                         const Rect& source,
                         const Rect& dest,
                         float opacity)
{
    drawImage(image, source, dest, RoundedRect {}, ImageStyle {.opacity = opacity});
}

void Graphics::drawImage(const ImageRef& image,
                         const Rect& source,
                         const Rect& dest,
                         const RoundedRect& corners,
                         float opacity)
{
    drawImage(image, source, dest, corners, ImageStyle {.opacity = opacity});
}

void Graphics::drawImage(const ImageRef& image,
                         const Rect& dest,
                         const ImageStyle& style)
{
    if (image == nullptr)
        return;

    drawImage(
        image, {0.f, 0.f, (float) image->width, (float) image->height}, dest, style);
}

void Graphics::drawImage(const ImageRef& image,
                         const Rect& source,
                         const Rect& dest,
                         const ImageStyle& style)
{
    drawImage(image, source, dest, RoundedRect {}, style);
}

void Graphics::drawImage(const ImageRef& image,
                         const Rect& source,
                         const Rect& dest,
                         const RoundedRect& corners,
                         const ImageStyle& style)
{
    auto opacity = std::clamp(style.opacity, 0.f, 1.f);

    if (image == nullptr || image->width <= 0 || image->height <= 0 || dest.w <= 0.f
        || dest.h <= 0.f || opacity <= 0.f || style.tint.a <= 0.f)
        return;

    auto cut = corners.isRounded()
                   ? RoundedRect {toLocal(corners.rect), corners.radii}
                   : RoundedRect {};

    recordClip();

    auto width = (float) image->width;
    auto height = (float) image->height;

    auto uv = Rect {
        source.x / width, source.y / height, source.w / width, source.h / height};

    list.addImage({image, toLocal(dest), uv, {style.tint, style.mix, opacity}, cut});
}

float Graphics::drawText(std::string_view textToDraw, Point baselineLeft)
{
    recordClip();

    auto& glyphs = list.glyphStorage();
    auto first = glyphs.size();

    auto advance =
        text.layoutInto(glyphs, textToDraw, toLocal(baselineLeft), state.font);

    list.addGlyphRun(first, state.colour);

    return advance;
}

void Graphics::drawText(std::string_view textToDraw,
                        const Rect& area,
                        Justification justification)
{
    auto x = area.x;

    if (justification != Justification::Left)
    {
        auto width = text.measure(textToDraw, state.font);

        x = justification == Justification::Centred
                ? area.x + (area.w - width) * 0.5f
                : area.right() - width;
    }

    auto baseline = area.y + (area.h - lineHeight()) * 0.5f + ascent();

    drawText(textToDraw, {x, baseline});
}

float Graphics::measureText(std::string_view textToMeasure) const
{
    return text.measure(textToMeasure, state.font);
}

float Graphics::lineHeight() const
{
    return text.lineHeight(state.font);
}

float Graphics::ascent() const
{
    return text.ascent(state.font);
}

float Graphics::descent() const
{
    return text.descent(state.font);
}

FontMetrics Graphics::fontMetrics() const
{
    return text.metrics(state.font);
}

void Graphics::setFont(const Font& font)
{
    state.font = font;
}

void Graphics::setLetterSpacing(float spacing)
{
    state.font.letterSpacing = spacing;
}

void Graphics::setFontSize(float pointSize)
{
    state.font.pointSize = pointSize;
}

void Graphics::setFontStyle(FontStyle style)
{
    state.font.style = style;
}

void Graphics::translate(float x, float y)
{
    state.origin.x += x;
    state.origin.y += y;
}

void Graphics::reduceClipRegion(const Rect& rect)
{
    state.clip = state.clip.intersection(toLocal(rect));
}

void Graphics::reduceClipRegion(const Rect& rect, const CornerRadii& radii)
{
    reduceClipRegion(rect);

    auto shape = RoundedRect {rect, radii};

    if (shape.isEmpty() || !shape.isRounded())
        return;

    auto fitted = fittedRadii(shape);

    state.clipMask.add(GPUWidgets::ClipRoundedRect {toLocal(rect),
                                                    fitted.topLeft,
                                                    fitted.topRight,
                                                    fitted.bottomRight,
                                                    fitted.bottomLeft});
}

void Graphics::paintOver()
{
    list.addFence();
}

void Graphics::reduceClipToShape(const PathShape& shape)
{
    auto bounds = shape.getBounds();

    if (bounds.isEmpty())
        return;

    reduceClipRegion(bounds);

    if (shape.isEmpty() || shape.isMeshed())
        return;

    state.clipMask.add(
        GPUWidgets::ClipMaskRegion {toLocal(bounds), shape.getMaskUV()});
}

Rect Graphics::getClipBounds() const
{
    return {state.clip.x - state.origin.x,
            state.clip.y - state.origin.y,
            state.clip.w,
            state.clip.h};
}

bool Graphics::isClipEmpty() const
{
    return state.clip.isEmpty();
}

void Graphics::saveState()
{
    stack.add(state);
}

void Graphics::restoreState()
{
    if (stack.empty())
        return;

    state = stack.back();
    stack.erase(stack.end() - 1);
}

Color Graphics::getColour() const
{
    return state.colour;
}

bool Graphics::hasGradient() const
{
    return !state.gradient.isEmpty();
}

const Font& Graphics::getFont() const
{
    return state.font;
}

bool Graphics::hasClipShape() const
{
    return !state.clipMask.isEmpty();
}

Graphics::ScopedState::ScopedState(Graphics& graphicsToUse)
    : graphics(graphicsToUse)
{
    graphics.saveState();
}

Graphics::ScopedState::~ScopedState()
{
    graphics.restoreState();
}
} // namespace eacp::UI
