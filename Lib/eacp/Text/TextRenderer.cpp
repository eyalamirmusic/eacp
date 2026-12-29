#include "TextRenderer.h"
#include "GlyphAtlas.h"

#include <eacp/GPU/Frame/RenderPass.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace eacp::Text
{
TextRenderer::TextRenderer(float pointSizeToUse, std::string familyToUse)
    : defaultFont {std::move(familyToUse), pointSizeToUse}
{
}

TextRenderer::~TextRenderer() = default;

void TextRenderer::setViewport(Graphics::Point size, float scale)
{
    viewportSize = size;
    deviceScale = scale > 0.0f ? scale : 1.0f;
}

void TextRenderer::setSampleCount(int count)
{
    sampleCount = count;

    if (glyphs.has_value())
        glyphs->setSampleCount(count);
}

void TextRenderer::setGlyphEngine(GlyphEngine newEngine)
{
    engine = newEngine;
}

void TextRenderer::setFont(const Font& font)
{
    defaultFont = font;
}

void TextRenderer::setPointSize(float pointSizeToUse)
{
    defaultFont.pointSize = pointSizeToUse;
}

void TextRenderer::rebuildIfNeeded()
{
    if (atlas == nullptr)
    {
        auto request = FontRequest {};
        request.family = defaultFont.family;
        request.pointSize = defaultFont.pointSize;
        request.scale = deviceScale;
        request.engine = engine;

        atlas = makeOwned<GlyphAtlas>(rasterizerFaceFactory(), request);
    }
    else
    {
        atlas->setScale(deviceScale);
        atlas->setGlyphEngine(engine);
    }

    builtAtScale = deviceScale;
}

int TextRenderer::faceFor(const Font& font)
{
    rebuildIfNeeded();

    return atlas->findOrAddFace(font);
}

float TextRenderer::lineHeight()
{
    return lineHeight(defaultFont);
}

float TextRenderer::lineHeight(const Font& font)
{
    return metrics(font).lineHeight();
}

float TextRenderer::ascent()
{
    return ascent(defaultFont);
}

float TextRenderer::ascent(const Font& font)
{
    return metrics(font).ascent;
}

float TextRenderer::descent()
{
    return descent(defaultFont);
}

float TextRenderer::descent(const Font& font)
{
    return metrics(font).descent;
}

FontMetrics TextRenderer::metrics()
{
    return metrics(defaultFont);
}

FontMetrics TextRenderer::metrics(const Font& font)
{
    const auto face = faceFor(font);

    return atlas->metrics(font.style, face);
}

void TextRenderer::begin()
{
    rebuildIfNeeded();

    if (!glyphs.has_value())
    {
        glyphs.emplace();
        glyphs->setSampleCount(sampleCount);
    }

    glyphs->setViewportSize(viewportSize);
    glyphs->begin();
}

float TextRenderer::layout(std::string_view text,
                           Graphics::Point pen,
                           const Graphics::Color& color,
                           const Font& font,
                           bool emit,
                           Vector<PlacedGlyph>* into)
{
    const auto face = faceFor(font);
    const auto shaped = atlas->shape(text, font.variant(), face);
    const auto spacing = font.letterSpacing;

    if (!emit && spacing == 0.f)
        return shaped.advance;

    auto tracking = 0.f;
    auto previousCluster = -1;

    for (const auto& placed: shaped.glyphs)
    {
        if (previousCluster >= 0 && placed.cluster != previousCluster)
            tracking += spacing;

        previousCluster = placed.cluster;

        const auto& glyph = placed.slot;

        if (!emit || !glyph.valid || glyph.empty)
            continue;

        const auto glyphPen =
            Graphics::Point {pen.x + placed.pen.x + tracking, pen.y + placed.pen.y};

        if (into == nullptr)
        {
            queueGlyph(glyphPen, placed.key, font.variant(), face, color);
            continue;
        }

        auto destination = Graphics::Rect {glyphPen.x + glyph.offset.x,
                                           glyphPen.y + glyph.offset.y,
                                           glyph.src.w / builtAtScale,
                                           glyph.src.h / builtAtScale};

        into->add({glyphPen,
                   destination,
                   placed.key,
                   font.variant(),
                   face,
                   glyph.format == GlyphFormat::Color});
    }

    return shaped.advance + tracking;
}

namespace
{
constexpr float lightTextMinLuminance = 0.7f;
constexpr auto nearestWholePixel = SubpixelGrid {1, false};

std::array<float, 256> makeLinearLightOfBytes()
{
    auto table = std::array<float, 256> {};

    for (auto byte = std::size_t {0}; byte < table.size(); ++byte)
    {
        const auto encoded = (float) byte / 255.f;

        table[byte] = encoded <= 0.04045f
                          ? encoded / 12.92f
                          : std::pow((encoded + 0.055f) / 1.055f, 2.4f);
    }

    return table;
}

float linearLight(float channel)
{
    static const auto table = makeLinearLightOfBytes();
    const auto byte = std::lround(std::clamp(channel, 0.f, 1.f) * 255.f);

    return table[(std::size_t) byte];
}

TextTone coreGraphicsTone(const Graphics::Color& colour)
{
    constexpr auto middleMinLuminance = 1.f / 8.f;
    constexpr auto lightMinLuminance = 3.f / 8.f;

    const auto linear = Graphics::Color {
        linearLight(colour.r), linearLight(colour.g), linearLight(colour.b)};
    const auto luminance = linear.luminance();

    if (luminance >= lightMinLuminance)
        return TextTone::Light;

    return luminance >= middleMinLuminance ? TextTone::Middle : TextTone::Dark;
}

TextTone toneOf(const Graphics::Color& colour, GlyphEngine engine)
{
    if (drawsAsCoreGraphics(engine))
        return coreGraphicsTone(colour);

    return colour.luminance() >= lightTextMinLuminance ? TextTone::Light
                                                       : TextTone::Dark;
}

struct SnappedX
{
    float pixel = 0.f;
    int phase = 0;
};

SnappedX floorToPhase(float x, int phases)
{
    constexpr auto coreGraphicsBias = 1.f / 1024.f;

    const auto biased = x + coreGraphicsBias;
    const auto pixel = std::floor(biased);
    const auto phase = (int) ((biased - pixel) * (float) phases);

    return {pixel, std::min(phase, phases - 1)};
}

SnappedX roundToPhase(float x, int phases)
{
    const auto pixel = std::floor(x);
    const auto phase = (int) std::lround((x - pixel) * (float) phases);

    if (phase == phases)
        return {pixel + 1.f, 0};

    return {pixel, phase};
}
} // namespace

SnappedPen snapPen(Graphics::Point pen, float scale, const SubpixelGrid& grid)
{
    const auto x = pen.x * scale;
    const auto snapped =
        grid.floors ? floorToPhase(x, grid.phases) : roundToPhase(x, grid.phases);

    return {(int) snapped.pixel, (int) std::lround(pen.y * scale), snapped.phase};
}

struct TextRenderer::SnappedGlyph
{
    bool isDrawable() const { return slot.valid && !slot.empty; }

    GlyphSlot slot;
    SnappedPen pen;
};

TextRenderer::SnappedGlyph TextRenderer::snapGlyph(Graphics::Point pen,
                                                   GlyphKey key,
                                                   const FontVariant& variant,
                                                   int face,
                                                   const Graphics::Color& color)
{
    const auto grid = atlas->subpixelGrid(face);
    const auto snapped = snapPen(pen, builtAtScale, grid);
    auto glyph = SnappedGlyph {
        atlas->glyph(key, variant, face, snapped.phase, toneOf(color, engine)),
        snapped};

    if (glyph.slot.format == GlyphFormat::Color && grid.floors)
        glyph.pen = snapPen(pen, builtAtScale, nearestWholePixel);

    return glyph;
}

void TextRenderer::queueGlyph(Graphics::Point pen,
                              GlyphKey key,
                              const FontVariant& variant,
                              int face,
                              const Graphics::Color& color)
{
    const auto glyph = snapGlyph(pen, key, variant, face, color);

    if (!glyph.isDrawable())
        return;

    const auto& [slot, snapped] = glyph;

    const auto destination =
        Graphics::Rect {(float) snapped.x / builtAtScale + slot.offset.x,
                        (float) snapped.y / builtAtScale + slot.offset.y,
                        slot.src.w / builtAtScale,
                        slot.src.h / builtAtScale};

    glyphs->add(destination, slot.src, color, slot.format == GlyphFormat::Color);
}

float TextRenderer::draw(std::string_view text,
                         Graphics::Point baselineLeft,
                         const Graphics::Color& color,
                         FontStyle style)
{
    auto font = defaultFont;
    font.style = style;

    return draw(text, baselineLeft, color, font);
}

float TextRenderer::draw(std::string_view text,
                         Graphics::Point baselineLeft,
                         const Graphics::Color& color,
                         const Font& font)
{
    if (!glyphs.has_value())
        begin();

    return layout(text, baselineLeft, color, font, true);
}

float TextRenderer::layoutInto(Vector<PlacedGlyph>& into,
                               std::string_view text,
                               Graphics::Point baselineLeft,
                               const Font& font)
{
    return layout(text, baselineLeft, Graphics::Color::white(), font, true, &into);
}

void TextRenderer::drawGlyph(const PlacedGlyph& glyph,
                             const Graphics::Color& color,
                             Graphics::Point offset)
{
    if (!glyphs.has_value())
        begin();

    auto pen = Graphics::Point {glyph.pen.x + offset.x, glyph.pen.y + offset.y};
    queueGlyph(pen, glyph.key, glyph.variant, glyph.face, color);
}

void TextRenderer::drawMasks(const Vector<PlacedGlyph>& glyphsToDraw,
                             const Graphics::Color& color,
                             Graphics::Point offset,
                             const DrawGlyphMasks& draw)
{
    rebuildIfNeeded();
    drawMaskRange({glyphsToDraw.data(), glyphsToDraw.size()}, color, offset, draw);
}

void TextRenderer::drawMaskRange(Span<const PlacedGlyph> range,
                                 const Graphics::Color& color,
                                 Graphics::Point offset,
                                 const DrawGlyphMasks& draw)
{
    constexpr auto attempts = 2;
    const auto count = range.size();

    for (auto attempt = 0; attempt < attempts; ++attempt)
    {
        const auto before = generation();
        collectMasks(range, color, offset);

        // A lone glyph is placed after the clear it causes.
        if (generation() != before && count > 1)
            continue;

        drawCollectedMasks(draw);
        return;
    }

    const auto half = count / 2;
    drawMaskRange({range.data(), half}, color, offset, draw);
    drawMaskRange({range.data() + half, count - half}, color, offset, draw);
}

void TextRenderer::drawCollectedMasks(const DrawGlyphMasks& draw)
{
    auto first = 0;

    for (const auto& run: collectedRuns)
    {
        draw(atlas->shareTexture(run.format),
             run.format,
             {collectedMasks.data() + first, run.end - first});
        first = run.end;
    }
}

void TextRenderer::collectMasks(Span<const PlacedGlyph> range,
                                const Graphics::Color& color,
                                Graphics::Point offset)
{
    collectedMasks.clear();
    collectedRuns.clear();

    for (const auto& placed: range)
    {
        const auto pen =
            Graphics::Point {placed.pen.x + offset.x, placed.pen.y + offset.y};
        const auto glyph =
            snapGlyph(pen, placed.key, placed.variant, placed.face, color);

        if (!glyph.isDrawable())
            continue;

        const auto& [slot, snapped] = glyph;

        // Halves go down above the top too, as they do below it.
        const auto baseline =
            pen.y < 0.f ? (int) std::floor(pen.y * builtAtScale + 0.5f) : snapped.y;

        collectedMasks.add(
            {(int) slot.src.x,
             (int) slot.src.y,
             (int) slot.src.w,
             (int) slot.src.h,
             snapped.x + (int) std::lround(slot.offset.x * builtAtScale),
             baseline + (int) std::lround(slot.offset.y * builtAtScale)});

        if (collectedRuns.empty() || collectedRuns.back().format != slot.format)
            collectedRuns.add({slot.format});

        collectedRuns.back().end = collectedMasks.size();
    }
}

std::uint32_t TextRenderer::generation() const
{
    return atlas != nullptr ? atlas->generation() : 0;
}

float TextRenderer::measure(std::string_view text, FontStyle style)
{
    auto font = defaultFont;
    font.style = style;

    return measure(text, font);
}

float TextRenderer::measure(std::string_view text, const Font& font)
{
    return layout(text, {}, Graphics::Color::white(), font, false);
}

void TextRenderer::flush(GPU::RenderPass& pass)
{
    if (!glyphs.has_value() || atlas == nullptr)
        return;

    atlas->commit();

    if (clipAtlas != nullptr)
        glyphs->setClip(clip, *clipAtlas, clipOpaqueUV);
    else
        glyphs->clearClip();

    glyphs->flush(pass, *atlas);
}

void TextRenderer::setClip(const GPUWidgets::CoverageClip& clipToUse,
                           const GPU::Texture& coverageAtlas,
                           const Graphics::Rect& opaqueUV)
{
    clip = clipToUse;
    clipAtlas = &coverageAtlas;
    clipOpaqueUV = opaqueUV;
}

void TextRenderer::clearClip()
{
    clip = {};
    clipAtlas = nullptr;
}
} // namespace eacp::Text
