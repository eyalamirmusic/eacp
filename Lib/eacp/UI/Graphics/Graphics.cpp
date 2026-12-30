#include "Graphics.h"

#include "../Render/Layer.h"
#include "CanvasPainter.h"

#include <algorithm>
#include <cmath>

namespace eacp::UI
{
Graphics::Graphics(DrawList& listToUse,
                   GradientRamps& rampsToUse,
                   Text::TextRenderer& textToUse,
                   const Rect& bounds,
                   CanvasPainter* canvasToUse)
    : list(listToUse)
    , ramps(rampsToUse)
    , text(textToUse)
    , canvas(canvasToUse)
    , recordedClip(bounds)
{
    state.clip = bounds;
    state.font = text.getFont();
}

void Graphics::setBlendMode(BlendMode mode)
{
    if (canvas != nullptr)
        canvas->setBlendMode(mode);
    else if (mode != BlendMode::normal)
        LOG_ONCE("eacp: Graphics::setBlendMode is only supported in a component "
                 "painted on a canvas; drawing goes on in the normal mode");
}

void Graphics::setShadow(const Color& colour, Point offset, float blur)
{
    if (canvas != nullptr)
        canvas->setShadow(colour, offset, blur);
    else if (colour.a > 0.f)
        LOG_ONCE("eacp: Graphics::setShadow is only supported in a component "
                 "painted on a canvas; drawing goes on without a shadow");
}

void Graphics::clearShadow()
{
    if (canvas != nullptr)
        canvas->clearShadow();
}

void Graphics::setColour(const Color& colour)
{
    state.colour = colour;
}

namespace
{
// Maps the unit segment (0, 0)-(1, 0), or the unit circle, onto the gradient.
GPUWidgets::AffineTransform unitPlacementOf(const Gradient& gradient)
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

GPUWidgets::AffineTransform placementOf(const Gradient& gradient, Point origin)
{
    return unitPlacementOf(gradient)
        .then(gradient.transform)
        .then(GPUWidgets::AffineTransform::translation(origin.x, origin.y));
}

bool isDegenerate(const GPUWidgets::AffineTransform& placement)
{
    return std::abs(placement.getDeterminant()) < 1e-12f;
}

GradientFill::Kind fillKindOf(const Gradient& gradient)
{
    return gradient.kind == Gradient::Kind::Radial ? GradientFill::Kind::Radial
                                                   : GradientFill::Kind::Linear;
}
} // namespace

void Graphics::setGradient(const Gradient& gradient)
{
    if (canvas != nullptr)
    {
        setCanvasGradient(gradient);
        return;
    }

    auto rampV = ramps.rowFor(gradient);

    if (rampV < 0.f)
    {
        clearGradient();
        return;
    }

    auto placement = placementOf(gradient, state.origin);

    if (isDegenerate(placement))
    {
        clearGradient();
        return;
    }

    state.gradient.kind = fillKindOf(gradient);
    state.gradient.toGradientSpace = placement.inverted();
    state.gradient.spread = gradient.spread;
    state.gradient.rampV = rampV;
}

void Graphics::setCanvasGradient(const Gradient& gradient)
{
    clearGradient();

    if (gradient.isEmpty() || isDegenerate(placementOf(gradient, state.origin)))
        return;

    canvas->setGradient(gradient, state.origin);
    state.gradient.kind = fillKindOf(gradient);
}

void Graphics::clearGradient()
{
    state.gradient = {};

    if (canvas != nullptr)
        canvas->clearGradient();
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
    if (isTransformed() || hasTransformedClip())
        canvas->fillClip(state.clip, state.colour);
    else
        fillRect(getClipBounds());
}

void Graphics::fillAll(const Color& colour)
{
    setColour(colour);
    fillAll();
}

void Graphics::fillRect(const Rect& rect)
{
    if (canvas != nullptr)
        canvas->fillRect(toLocal(rect), state.colour);
    else
        fillRoundedRect(rect, 0.f);
}

void Graphics::fillRoundedRect(const Rect& rect, float cornerRadius)
{
    fillRoundedRect(rect, CornerRadii::all(cornerRadius));
}

void Graphics::fillRoundedRect(const Rect& rect, const CornerRadii& radii)
{
    if (canvas != nullptr)
    {
        canvas->fillRoundedRect({toLocal(rect), radii}, state.colour);
        return;
    }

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
    if (canvas != nullptr)
    {
        auto placed = shadow;
        placed.box = toLocal(shadow.box);
        canvas->drawShadow(placed, state.colour);
        return;
    }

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
    drawRect(rect, BorderWidths::all(thickness));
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
    if (canvas != nullptr)
    {
        canvas->drawBorder({toLocal(rect), radii}, widths, state.colour);
        return;
    }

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
    if (canvas != nullptr)
    {
        canvas->drawLine(toLocal(a), toLocal(b), thickness, state.colour);
        return;
    }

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
    if (canvas != nullptr)
    {
        canvas->fillPath(shape, state.origin, state.colour);
        return;
    }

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
    auto target = toLocal(layer.getBounds());

    if (canvas != nullptr)
    {
        canvas->drawLayer(layer, target);
        return;
    }

    recordClip();

    list.addLayer(layer, target);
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

    if (canvas != nullptr)
    {
        canvas->drawImage(
            image, source, toLocal(dest), cut, {style.tint, style.mix, opacity});
        return;
    }

    recordClip();

    auto width = (float) image->width;
    auto height = (float) image->height;

    auto uv = Rect {
        source.x / width, source.y / height, source.w / width, source.h / height};

    list.addImage({image, toLocal(dest), uv, {style.tint, style.mix, opacity}, cut});
}

float Graphics::drawText(std::string_view textToDraw, Point baselineLeft)
{
    if (canvas != nullptr)
        return canvas->drawText(
            text, textToDraw, toLocal(baselineLeft), state.font, state.colour);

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

bool Graphics::isTransformed() const
{
    return canvas != nullptr && canvas->isTransformed();
}

bool Graphics::hasTransformedClip() const
{
    return canvas != nullptr && canvas->hasTransformedClip();
}

void Graphics::addTransform(const GPUWidgets::AffineTransform& transform)
{
    const auto& [a, b, c, d, x, y] = transform;
    auto isTranslation = a == 1.f && b == 0.f && c == 0.f && d == 1.f
                         && std::isfinite(x) && std::isfinite(y);

    if (isTranslation)
        translate(x, y);
    else if (canvas != nullptr)
        state.origin = canvas->addTransform(transform, state.origin);
    else
        LOG_ONCE("eacp: Graphics::addTransform, rotate and scale are only supported "
                 "in a component painted on a canvas; drawing goes on without the "
                 "transform");
}

void Graphics::rotate(float radians, Point centre)
{
    auto rotation = GPUWidgets::AffineTransform::rotation(radians);

    if (canvas == nullptr || !std::isfinite(centre.x) || !std::isfinite(centre.y))
    {
        addTransform(rotation.about(centre));
        return;
    }

    // Not one transform, whose offset in floats would miss whole pixels.
    translate(centre.x, centre.y);
    addTransform(rotation);
    translate(-centre.x, -centre.y);
}

void Graphics::scale(float x, float y)
{
    addTransform(GPUWidgets::AffineTransform::scaling(x, y));
}

void Graphics::reduceClipRegion(const Rect& rect)
{
    if (isTransformed())
    {
        canvas->reduceClip(toLocal(rect));
        return;
    }

    state.clip = state.clip.intersection(toLocal(rect));

    if (canvas != nullptr)
        canvas->reduceClip(state.clip);
}

void Graphics::reduceClipRegion(const Rect& rect, const CornerRadii& radii)
{
    auto shape = RoundedRect {rect, radii};
    auto isPlain = shape.isEmpty() || !shape.isRounded();

    // Under a transform the rect would cut the edges it shares a second time.
    if (isPlain || !isTransformed())
        reduceClipRegion(rect);

    if (isPlain)
        return;

    if (canvas != nullptr)
        canvas->reduceClip({toLocal(rect), radii});

    auto fitted = fittedRadii(shape);

    state.clipMask.add(GPUWidgets::ClipRoundedRect {toLocal(rect),
                                                    fitted.topLeft,
                                                    fitted.topRight,
                                                    fitted.bottomRight,
                                                    fitted.bottomLeft});
}

void Graphics::paintOver()
{
    if (canvas == nullptr)
        list.addFence();
}

void Graphics::reduceClipToShape(const PathShape& shape)
{
    if (canvas != nullptr)
    {
        auto box = canvas->getClipBox(shape, state.origin);

        if (!isTransformed())
            reduceClipRegion(box);

        canvas->reduceClip(shape, state.origin);
        state.clipMask.add(
            GPUWidgets::ClipMaskRegion {toLocal(box), shape.getMaskUV()});
        return;
    }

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
    if (isTransformed() || hasTransformedClip())
        return canvas->getClipBounds(state.clip, state.origin);

    return {state.clip.x - state.origin.x,
            state.clip.y - state.origin.y,
            state.clip.w,
            state.clip.h};
}

bool Graphics::isClipEmpty() const
{
    return getClipBounds().isEmpty();
}

void Graphics::saveState()
{
    stack.add(state);

    if (canvas != nullptr)
        canvas->saveState();
}

void Graphics::restoreState()
{
    auto canRestore =
        layerStarts.empty() ? !stack.empty() : stack.size() > layerStarts.back();

    if (canRestore)
        popState();
}

void Graphics::popState()
{
    state = stack.back();
    stack.erase(stack.end() - 1);

    if (canvas != nullptr)
        canvas->restoreState();
}

void Graphics::beginTransparencyLayer(float opacity)
{
    saveState();
    openTransparencyLayer(opacity);
}

void Graphics::beginTransparencyLayer(const Rect& bounds, float opacity)
{
    auto isFinite = std::isfinite(bounds.x) && std::isfinite(bounds.y)
                    && std::isfinite(bounds.w) && std::isfinite(bounds.h);

    auto drawsSomething = isFinite && !bounds.isEmpty() && std::isfinite(opacity);

    saveState();

    if (drawsSomething && canvas != nullptr && canvas->hasShadow())
    {
        openShadowedTransparencyLayer(bounds, opacity);
        return;
    }

    reduceClipRegion(isFinite ? bounds : Rect {});
    openTransparencyLayer(opacity);
}

void Graphics::openShadowedTransparencyLayer(const Rect& bounds, float opacity)
{
    auto placed = toLocal(bounds);

    layerStarts.add(stack.size());

    if (!isTransformed())
        state.clip = state.clip.intersection(placed);

    canvas->beginTransparencyLayer(placed, std::clamp(opacity, 0.f, 1.f));
}

void Graphics::openTransparencyLayer(float opacity)
{
    layerStarts.add(stack.size());

    if (canvas == nullptr)
    {
        LOG_ONCE("eacp: Graphics::beginTransparencyLayer is only supported in a "
                 "component painted on a canvas; its contents are drawn directly");
        return;
    }

    if (!std::isfinite(opacity))
        reduceClipRegion(Rect {});

    canvas->beginTransparencyLayer(std::clamp(opacity, 0.f, 1.f));
}

void Graphics::endTransparencyLayer()
{
    if (layerStarts.empty())
        return;

    while (stack.size() > layerStarts.back())
        popState();

    layerStarts.erase(layerStarts.end() - 1);

    if (canvas != nullptr)
        canvas->endTransparencyLayer();

    popState();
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

Graphics::ScopedTransparencyLayer::ScopedTransparencyLayer(Graphics& graphicsToUse,
                                                           float opacity)
    : graphics(graphicsToUse)
{
    graphics.beginTransparencyLayer(opacity);
}

Graphics::ScopedTransparencyLayer::ScopedTransparencyLayer(Graphics& graphicsToUse,
                                                           const Rect& bounds,
                                                           float opacity)
    : graphics(graphicsToUse)
{
    graphics.beginTransparencyLayer(bounds, opacity);
}

Graphics::ScopedTransparencyLayer::~ScopedTransparencyLayer()
{
    graphics.endTransparencyLayer();
}
} // namespace eacp::UI
