#include "ColorCanvas.h"
#include "ImageCaster.h"

#include <algorithm>
#include <cmath>

namespace eacp::Canvas
{
namespace
{
constexpr auto largestShapeBox = std::int64_t {1} << 26;

std::int64_t pixelCountOf(const PixelBox& box)
{
    return (std::int64_t) (box.right - box.left) * (box.bottom - box.top);
}

PixelBox boxAround(const PixelBox& a, const PixelBox& b)
{
    return {std::min(a.left, b.left),
            std::min(a.top, b.top),
            std::max(a.right, b.right),
            std::max(a.bottom, b.bottom)};
}

Path moved(const Path& path, const ShadowShift& shift)
{
    auto isStill = shift.right == 0 && shift.up == 0;
    auto move =
        Transform {1.0, 0.0, 0.0, 1.0, (double) shift.right, (double) shift.up};
    return isStill ? path : transformed(path, move);
}

bool isVisible(const Shadow& shadow, double casterAlpha)
{
    return (float) (shadow.alpha * casterAlpha) * 255.0f >= 1.0f;
}

int alphaByteOf(double alpha)
{
    return premultiply(1.0, 1.0, 1.0, alpha).a;
}
} // namespace

ColorCanvas::Surface::Surface(const PixelBox& boxToUse,
                              const PixelBox& frameToUse,
                              BitmapAlpha alphaToUse)
    : box(boxToUse)
    , frame(frameToUse)
    , bitmap(boxToUse.right - boxToUse.left, boxToUse.bottom - boxToUse.top)
    , alpha(alphaToUse)
{
}

Rgba8& ColorCanvas::Surface::at(int x, int rowFromTop)
{
    return bitmap.at(x - box.left, rowFromTop - box.top);
}

ColorCanvas::ColorCanvas(int widthToUse, int heightToUse, BitmapAlpha alphaToUse)
    : width(widthToUse)
    , height(heightToUse)
    , base({0, 0, widthToUse, heightToUse},
           {0, 0, widthToUse, heightToUse},
           alphaToUse)
{
}

void ColorCanvas::setFillColor(double red, double green, double blue, double alpha)
{
    state.fill = {unitInterval(red),
                  unitInterval(green),
                  unitInterval(blue),
                  unitInterval(alpha)};
}

void ColorCanvas::setStrokeColor(double red, double green, double blue, double alpha)
{
    state.stroke = {unitInterval(red),
                    unitInterval(green),
                    unitInterval(blue),
                    unitInterval(alpha)};
}

void ColorCanvas::setAlpha(double alpha)
{
    state.globalAlpha = unitInterval(alpha);
}

void ColorCanvas::setBlendMode(BlendMode mode)
{
    state.mode = mode;
}

void ColorCanvas::setShadow(
    Point offset, double blur, double red, double green, double blue, double alpha)
{
    state.shadow = Shadow {offset, blur, red, green, blue, alpha};
}

void ColorCanvas::clearShadow()
{
    state.shadow.reset();
}

void ColorCanvas::fill(const Path& path, FillRule rule)
{
    auto within = [&](const BitmapPlace& place)
    { return coverageOf(path, rule, place); };
    auto clipped =
        [&](const std::optional<PixelBox>& shadowedClip, const ShadowShift& shift)
    { return state.clip.fill(moved(path, shift), rule, getPlace(), shadowedClip); };
    draw({within, clipped, true}, state.fill);
}

void ColorCanvas::fillRect(const Rect& rect)
{
    auto within = [&](const BitmapPlace& place)
    { return coverageOfFillRect(rect, place); };
    auto clipped =
        [&](const std::optional<PixelBox>& shadowedClip, const ShadowShift& shift)
    {
        if (!shadowedClip)
            return state.clip.fillRect(rect, getPlace());

        auto shifted = quantizedFillRect(rect);
        shifted.x += shift.right;
        shifted.y += shift.up;
        return state.clip.fillRect(shifted, getPlace(), shadowedClip);
    };
    draw({within, clipped, true}, state.fill);
}

void ColorCanvas::stroke(const Path& path,
                         const StrokeStyle& style,
                         const Transform& transform)
{
    auto place = getPlace();
    auto device = deviceStroke(path, style, transform);

    if (!device || place.isEmpty())
        return;

    auto thinWithin = [&](const BitmapPlace& bitmap)
    {
        auto moved = deviceStroke(path, style, bitmap.toBitmap().after(transform));

        if (!moved)
            return ShapeCoverage {{bitmap.width(), bitmap.height()}};

        return ShapeCoverage {
            strokeCoverage(*moved, bitmap.width(), bitmap.height())};
    };

    auto within = [&](const BitmapPlace& bitmap)
    {
        return device->thin ? thinWithin(bitmap)
                            : coverageOf(device->outline, FillRule::nonZero, bitmap);
    };

    auto clipped =
        [&](const std::optional<PixelBox>& shadowedClip, const ShadowShift& shift)
    {
        if (!device->thin)
            return state.clip.fill(moved(device->outline, shift),
                                   FillRule::nonZero,
                                   place,
                                   shadowedClip);

        auto coverage = place.isWholeCanvas()
                            ? strokeCoverage(*device, width, height)
                            : thinWithin(place).mask;
        return state.clip.apply(place.inFrame(std::move(coverage)), place);
    };

    draw({within, clipped}, state.stroke);
}

void ColorCanvas::fillGlyph(const Path& outline, const GlyphStyle& style, Point pen)
{
    auto inked = style;
    inked.smoothingLevel =
        smoothingLevelOf(state.fill.red, state.fill.green, state.fill.blue);
    auto place = getPlace();

    if (place.isEmpty())
        return;

    auto within = [&](const BitmapPlace& bitmap)
    {
        return ShapeCoverage {rasterizeGlyph(outline,
                                             inked,
                                             bitmap.toBitmap().apply(pen),
                                             bitmap.width(),
                                             bitmap.height())};
    };
    auto clipped = [&](const std::optional<PixelBox>&, const ShadowShift&)
    { return state.clip.apply(place.inFrame(within(place).mask), place); };
    draw({within, clipped}, state.fill);
}

void ColorCanvas::draw(const Shape& shape, const Ink& ink)
{
    if (state.shadow && state.shadow->alpha > 0.0)
        drawWithShadow(shape, ink, *state.shadow);
    else
        paint(shape.clipped(std::nullopt, {}), ink);
}

void ColorCanvas::drawWithShadow(const Shape& shape,
                                 const Ink& ink,
                                 const Shadow& shadow)
{
    auto clipBox = getClipPixelBox();

    if (!clipBox)
        return;

    auto weights = shadowWeights(shadowRadius(shadow.blur));
    auto shapeBox = shadowedShapeBox(*clipBox, shadow);
    auto isShared = pixelCountOf(shapeBox) <= largestShapeBox;
    auto place = BitmapPlace {isShared ? shapeBox
                                       : shadowCasterBox(*clipBox, shadow, weights),
                              getTarget().frame,
                              width,
                              height};
    auto coverage = shape.within(place);
    auto shadowInk =
        Ink {shadow.red, shadow.green, shadow.blue, shadow.alpha * ink.alpha};
    auto isClearingFill = shape.isFill && state.mode == BlendMode::clear;
    auto castingAlpha = isClearingFill ? 1.0 : ink.alpha * state.globalAlpha;

    if (isVisible(shadow, castingAlpha))
    {
        auto shift = shadowShiftOf(shadow);
        auto isSharpBox = coverage.isBox && weights.size() == 1;
        auto throughClip = [&]
        {
            if (isSharpBox && state.clip.isPartialRect())
                return shape.clipped(clipBox, shift);

            auto cast = castShadow(
                coverage.mask, place.box, shift, weights, *clipBox, place.frame);
            return state.clip.apply(std::move(cast), place, isSharpBox);
        };
        paint(throughClip(), shadowInk);
    }

    if (isShared && !coverage.isBox)
        paint(state.clip.apply(place.inFrame(std::move(coverage.mask)), place), ink);
    else
        paint(shape.clipped(clipBox, {}), ink);
}

void ColorCanvas::castImageShadow(const Mask& caster, const PixelBox& casterBox)
{
    auto clipBox = getClipPixelBox();

    if (!clipBox || !isVisible(*state.shadow, state.globalAlpha))
        return;

    const auto& shadow = *state.shadow;
    auto place = getPlace();
    auto cast = castShadow(caster,
                           casterBox,
                           shadowShiftOf(shadow),
                           shadowWeights(shadowRadius(shadow.blur)),
                           *clipBox,
                           place.frame);
    paint(state.clip.apply(std::move(cast), place),
          {shadow.red, shadow.green, shadow.blue, shadow.alpha});
}

void ColorCanvas::drawLinearGradient(const Vector<GradientStop>& stops,
                                     Point start,
                                     Point end,
                                     GradientExtent extent,
                                     const Transform& transform)
{
    using Place = GradientSample::Place;

    auto box = getShadingBox();

    if (!box)
        return;

    auto place = getPlace();
    auto plan = planLinearGradient(stops,
                                   start,
                                   end,
                                   extent,
                                   place.toBitmap().after(transform),
                                   place.toBitmap(*box),
                                   place.height());

    if (!plan)
        return;

    auto colourAt = [&](int x, int row) -> std::optional<Rgba16>
    {
        auto sample = plan->cells.at(x, row);

        if ((sample.place == Place::beforeStart && !extent.beforeStart)
            || (sample.place == Place::afterEnd && !extent.afterEnd))
            return std::nullopt;

        return plan->ramp.at(sample.cell);
    };

    auto tileColumn = [&](int x, int) { return plan->tileColumn(x); };
    paintShading({colourAt, tileColumn, plan->tileOrigin}, *box);
}

void ColorCanvas::drawRadialGradient(const Vector<GradientStop>& stops,
                                     Point startCentre,
                                     double startRadius,
                                     Point endCentre,
                                     double endRadius,
                                     GradientExtent extent,
                                     const Transform& transform)
{
    using Place = GradientSample::Place;

    auto box = getShadingBox();

    if (!box)
        return;

    auto place = getPlace();
    auto plan = planRadialGradient(stops,
                                   startCentre,
                                   startRadius,
                                   endCentre,
                                   endRadius,
                                   extent,
                                   place.toBitmap().after(transform),
                                   place.toBitmap(*box),
                                   place.width(),
                                   place.height());

    if (!plan)
        return;

    auto sampleAt = [&](int x, int row) -> std::optional<GradientSample>
    {
        if (!plan->cells.isEmpty())
            return plan->cells.at(x, row, extent);

        auto t = plan->field.at({x + 0.5, place.height() - row - 0.5}, extent);

        if (!t)
            return std::nullopt;

        return sampleOf(*t, plan->ramp.getCellCount());
    };

    auto colourAt = [&](int x, int row) -> std::optional<Rgba16>
    {
        auto found = sampleAt(x, row);

        if (!found)
            return std::nullopt;

        auto sample = *found;

        if ((sample.place == Place::beforeStart && !extent.beforeStart)
            || (sample.place == Place::afterEnd && !extent.afterEnd))
            return std::nullopt;

        return plan->ramp.at(sample.cell);
    };

    auto tileColumn = [&](int x, int row)
    { return plan->tileColumn(x, row, place.height()); };

    paintShading({colourAt, tileColumn, plan->tileOrigin}, *box);
}

void ColorCanvas::setInterpolation(Interpolation quality)
{
    state.interpolation = quality;
}

bool ColorCanvas::drawImage(const ImageView& image,
                            const Rect& destination,
                            const Transform& transform)
{
    auto place = getPlace();
    auto clipBox = getClipPixelBox();
    auto area = clipBox ? place.toBitmap(*clipBox) : PixelBox {};
    auto isUpright = transform.b == 0.0 && transform.c == 0.0 && transform.a > 0.0
                     && transform.d > 0.0;

    if (isUpright)
    {
        auto corner = transform.apply({destination.x, destination.y});
        auto size = Point {transform.a * destination.width,
                           transform.d * destination.height};
        auto fromTop = Rect {corner.x - place.box.left,
                             (double) (height - place.box.top) - corner.y - size.y,
                             size.x,
                             size.y};

        if (!ImageSampler::canSample(image, fromTop))
            return false;

        if (clipBox)
        {
            if (castsShadow())
                castUprightImageShadow(image, {corner.x, corner.y, size.x, size.y});

            auto areaToKeep = place.toBitmap(*getShadingBox());
            auto sampler = ImageSampler {
                image, fromTop, corner.y, state.interpolation, area, areaToKeep};
            paintImage(sampler, sampler.isWhole(), sampler.isReducedToPixels());
        }

        return true;
    }

    auto toBitmap = Transform {1.0,
                               0.0,
                               0.0,
                               -1.0,
                               (double) -place.box.left,
                               (double) (height - place.box.top)}
                        .after(transform);

    if (!TransformedImageSampler::canSample(image, destination, toBitmap))
        return false;

    if (clipBox)
    {
        if (castsShadow())
            castTransformedImageShadow(image, destination, transform);

        auto sampler = TransformedImageSampler {
            image, destination, toBitmap, state.interpolation, area};
        paintImage(sampler, false, false);
    }

    return true;
}

void ColorCanvas::castUprightImageShadow(const ImageView& image, const Rect& rect)
{
    auto clipBox = getClipPixelBox();

    if (!clipBox)
        return;

    auto grown = shadowedShapeBox(*clipBox, *state.shadow);
    auto caster = ImageCaster {image, rect, height, grown, grown};

    if (pixelCountOf(caster.getPixelBox()) > largestShapeBox)
        caster = ImageCaster {image, rect, height, *clipBox, grown};

    if (caster.getPixelBox() != PixelBox {})
        castImageShadow(caster.getAlpha(state.interpolation), caster.getPixelBox());
}

void ColorCanvas::castTransformedImageShadow(const ImageView& image,
                                             const Rect& rect,
                                             const Transform& transform)
{
    auto clipBox = getClipPixelBox();

    if (!clipBox)
        return;

    auto grown = shadowedShapeBox(*clipBox, *state.shadow);
    auto caster = TransformedImageCaster {image, rect, transform, height, grown};

    if (pixelCountOf(caster.getPixelBox()) > largestShapeBox)
        caster = TransformedImageCaster {image, rect, transform, height, *clipBox};

    if (caster.getPixelBox() != PixelBox {})
        castImageShadow(caster.getAlpha(state.interpolation), caster.getPixelBox());
}

template <typename Sampler>
void ColorCanvas::paintImage(Sampler& sampler, bool isWhole, bool isReducedToPixels)
{
    auto place = getPlace();
    auto box = sampler.getPixelBox();

    if (box == PixelBox {})
        return;

    auto onCanvas = PixelBox {box.left + place.box.left,
                              box.top + place.box.top,
                              box.right + place.box.left,
                              box.bottom + place.box.top};
    auto clipCoverage = getClipCoverageOf({onCanvas, onCanvas, width, height});
    auto alpha = alphaByteOf(state.globalAlpha);
    auto isFaded = (float) state.globalAlpha < 1.0f;
    auto landsAsLayer = !isFaded && isWhole;
    auto meetsPixels = !isFaded && (isWhole || isReducedToPixels);
    auto edges = meetsPixels ? state.clip.getEdgesWithin(onCanvas) : ClipEdges::soft;
    auto& target = getTarget();
    auto replacesPixels =
        alpha == 255
        && (state.mode == BlendMode::normal || state.mode == BlendMode::copy);
    auto fillsIgnoredAlpha =
        meetsPixels && !landsAsLayer && edges == ClipEdges::hard
        && target.alpha == BitmapAlpha::ignored
        && (state.mode == BlendMode::normal || state.mode == BlendMode::sourceAtop);

    auto blended = [&](Rgba8 pixel, Rgba8 source, int covered)
    {
        if (replacesPixels && covered == 255 && source.a == 255)
            return source;

        return landsAsLayer
                   ? blendLayer(
                         pixel, source, covered, edges, state.mode, target.alpha)
                   : blendShading(
                         pixel, source, alpha, covered, state.mode, target.alpha);
    };

    for (auto row = box.top; row < box.bottom; ++row)
    {
        sampler.setRow(row);
        auto [left, right] = sampler.getColumns();

        for (auto x = left; x < right; ++x)
        {
            auto throughClip = (int) clipCoverage.at(x - box.left, row - box.top);
            auto covered = sampler.coverageAt(x) * throughClip / 255;

            if (covered == 0)
                continue;

            auto& pixel = target.bitmap.at(x, row);
            pixel = blended(pixel, sampler.at(x), covered);

            if (fillsIgnoredAlpha)
                pixel.a = 255;
        }
    }
}

Mask ColorCanvas::getClipCoverage() const
{
    return getClipCoverageOf({width, height});
}

Mask ColorCanvas::getClipCoverageOf(const BitmapPlace& place) const
{
    auto framed = place.framePlace();
    return state.clip.apply(Mask {framed.width(), framed.height(), 255}, place);
}

std::optional<PixelBox> ColorCanvas::getShadingBox() const
{
    auto box = getClipPixelBox();

    if (!box || !castsShadow())
        return box;

    return shadowedShapeBox(*box, *state.shadow);
}

bool ColorCanvas::castsShadow() const
{
    return state.shadow && isVisible(*state.shadow, 1.0);
}

std::optional<PixelBox> ColorCanvas::getClipPixelBox() const
{
    return state.clip.getPixelBox(getPlace());
}

std::optional<Rgba8>
    ColorCanvas::Shading::at(int x, int rowFromTop, int leftOfBox) const
{
    auto colour = colourAt(x, rowFromTop);

    if (!colour)
        return std::nullopt;

    auto firstColumn = std::max(tileOrigin[0], leftOfBox);
    auto column =
        firstColumn - tileOrigin[0] + tileColumn(x - firstColumn, rowFromTop);
    return dither(*colour, column, rowFromTop - tileOrigin[1]);
}

void ColorCanvas::paintShading(const Shading& shading, const PixelBox& shadingBox)
{
    auto clipBox = getClipPixelBox();

    if (!clipBox)
        return;

    auto place = getPlace();

    if (castsShadow())
    {
        auto casterBox = intersectBoxes(shadingBox, place.box);
        auto box = place.toBitmap(casterBox);
        auto caster = Mask {box.right - box.left, box.bottom - box.top};

        for (auto row = 0; row < caster.height; ++row)
            for (auto x = 0; x < caster.width; ++x)
                if (auto source = shading.at(box.left + x, box.top + row, box.left))
                    caster.at(x, row) = source->a;

        castImageShadow(caster, casterBox);
    }

    auto alpha = alphaByteOf(state.globalAlpha);
    auto& target = getTarget();
    auto clipCoverage = getClipCoverageOf(place);
    auto box = place.toBitmap(*clipBox);
    auto toFrameColumn = place.box.left - place.frame.left;
    auto toFrameRow = place.box.top - place.frame.top;

    for (auto row = box.top; row < box.bottom; ++row)
        for (auto x = box.left; x < box.right; ++x)
        {
            auto covered =
                (int) clipCoverage.at(x + toFrameColumn, row + toFrameRow);

            if (covered == 0)
                continue;

            auto source = shading.at(x, row, box.left);

            if (!source)
                continue;

            auto& pixel = target.bitmap.at(x, row);
            pixel = blendShading(
                pixel, *source, alpha, covered, state.mode, target.alpha);
        }
}

void ColorCanvas::clip(const Path& path, FillRule rule)
{
    state.clip.intersect(path, rule, getPlace());
}

void ColorCanvas::save()
{
    savedStates.add(state);
}

void ColorCanvas::restore()
{
    if (savedStates.empty())
        return;

    state = std::move(savedStates.back());
    savedStates.erase(savedStates.end() - 1, savedStates.end());
}

void ColorCanvas::paint(const Mask& coverage, const Ink& ink)
{
    auto source =
        premultiply(ink.red, ink.green, ink.blue, ink.alpha * state.globalAlpha);

    auto& target = getTarget();

    for (auto row = target.box.top; row < target.box.bottom; ++row)
        for (auto x = target.box.left; x < target.box.right; ++x)
            if (auto value =
                    coverage.at(x - target.frame.left, row - target.frame.top);
                value != 0)
            {
                auto& pixel = target.at(x, row);
                pixel = blend(pixel, source, value, state.mode, target.alpha);
            }
}

ColorCanvas::Surface& ColorCanvas::getTarget()
{
    return layers.empty() ? base : layers.back();
}

BitmapPlace ColorCanvas::getPlace() const
{
    const auto& target = layers.empty() ? base : layers.back();
    return {target.box, target.frame, width, height};
}

void ColorCanvas::beginLayer()
{
    openLayer(getLayerArea());
}

void ColorCanvas::beginLayer(const Rect& rect)
{
    auto area = getLayerArea();
    auto isGrown = castsShadow() && area != getClipPixelBox();

    if (!isGrown || area == PixelBox {})
    {
        openLayer(intersectBoxes(wholePixelsOf(rect, area, height), area));
        return;
    }

    auto reach = shadowedShapeBox(area, *state.shadow);
    auto whole = wholePixelsOf(rect, reach, height);
    openLayer(intersectBoxes(shadowedShapeBox(whole, *state.shadow), area));
}

PixelBox ColorCanvas::getLayerArea() const
{
    auto clipBox = getClipPixelBox();

    if (!clipBox)
        return {};

    if (!castsShadow())
        return *clipBox;

    auto grown = shadowedShapeBox(*clipBox, *state.shadow);
    auto frame = boxAround(getPlace().frame, grown);
    return pixelCountOf(frame) <= largestShapeBox ? grown : *clipBox;
}

void ColorCanvas::openLayer(const PixelBox& box)
{
    auto frame = getTarget().frame;

    if (box != PixelBox {})
        frame = boxAround(frame, box);

    save();
    state.globalAlpha = 1.0;
    state.mode = BlendMode::normal;
    state.clip = {};
    state.shadow.reset();
    layers.add(Surface {box, frame, BitmapAlpha::premultiplied});
}

void ColorCanvas::endLayer()
{
    restore();

    if (layers.empty())
        return;

    auto layer = std::move(layers.back());
    layers.erase(layers.end() - 1, layers.end());

    if (castsShadow())
        castLayerShadow(layer);

    paintLayer(layer);
}

void ColorCanvas::castLayerShadow(const Surface& layer)
{
    auto caster = Mask {layer.bitmap.width, layer.bitmap.height};

    for (auto i = 0; i < caster.pixels.size(); ++i)
        caster.pixels[i] = layer.bitmap.pixels[i].a;

    castImageShadow(caster, layer.box);
}

void ColorCanvas::paintLayer(Surface& layer)
{
    auto& target = getTarget();
    auto box = intersectBoxes(layer.box, target.box);
    auto coverage = getClipCoverageOf(getPlace());
    auto clipBox = getClipPixelBox().value_or(PixelBox {});
    auto edges = state.clip.getEdgesWithin(intersectBoxes(box, clipBox));
    auto isFaded = (float) state.globalAlpha < 1.0f;
    auto alpha = alphaByteOf(state.globalAlpha);

    for (auto row = box.top; row < box.bottom; ++row)
        for (auto x = box.left; x < box.right; ++x)
        {
            auto covered =
                (int) coverage.at(x - target.frame.left, row - target.frame.top);

            if (covered == 0)
                continue;

            auto source = layer.at(x, row);
            auto& pixel = target.at(x, row);
            pixel =
                isFaded
                    ? blendShading(
                          pixel, source, alpha, covered, state.mode, target.alpha)
                    : blendLayer(
                          pixel, source, covered, edges, state.mode, target.alpha);
        }
}
} // namespace eacp::Canvas
