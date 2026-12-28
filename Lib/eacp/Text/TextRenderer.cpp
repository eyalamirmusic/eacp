#include "TextRenderer.h"
#include "GlyphAtlas.h"

#include <eacp/Core/Platform/Platform.h>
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

        atlas = makeOwned<GlyphAtlas>(rasterizerFaceFactory(), request);
    }
    else
    {
        atlas->setScale(deviceScale);
    }

    builtAtScale = deviceScale;
}

int TextRenderer::faceFor(const Font& font)
{
    rebuildIfNeeded();
    used = true;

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
                           Vector<PlacedGlyph>* into)
{
    const auto face = faceFor(font);
    const auto shaped = atlas->shape(text, font.variant(), face);
    const auto spacing = font.letterSpacing;

    auto tracking = 0.f;
    auto previousCluster = -1;

    for (const auto& placed: shaped.glyphs)
    {
        if (previousCluster >= 0 && placed.cluster != previousCluster)
            tracking += spacing;

        previousCluster = placed.cluster;

        const auto& glyph = placed.slot;

        if (!glyph.valid || glyph.empty)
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

TextTone toneOf(const Graphics::Color& colour)
{
    if (Platform::isApple())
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
    const auto snapped = grid.floors ? floorToPhase(x, grid.phases)
                                     : roundToPhase(x, grid.phases);

    return {(int) snapped.pixel, (int) std::lround(pen.y * scale), snapped.phase};
}

void TextRenderer::queueGlyph(Graphics::Point pen,
                              GlyphKey key,
                              const FontVariant& variant,
                              int face,
                              const Graphics::Color& color)
{
    const auto grid = atlas->subpixelGrid(face);
    auto snapped = snapPen(pen, builtAtScale, grid);
    const auto slot =
        atlas->glyph(key, variant, face, snapped.phase, toneOf(color));

    if (!slot.valid || slot.empty)
        return;

    if (slot.format == GlyphFormat::Color && grid.floors)
        snapped = snapPen(pen, builtAtScale, nearestWholePixel);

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

    return layout(text, baselineLeft, color, font);
}

float TextRenderer::layoutInto(Vector<PlacedGlyph>& into,
                               std::string_view text,
                               Graphics::Point baselineLeft,
                               const Font& font)
{
    return layout(text, baselineLeft, Graphics::Color::white(), font, &into);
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

namespace
{
float spacedAdvance(const ShapedText& shaped, float spacing)
{
    if (spacing == 0.f)
        return shaped.advance;

    auto tracking = 0.f;
    auto previousCluster = -1;

    for (const auto& placed: shaped.glyphs)
    {
        if (previousCluster >= 0 && placed.cluster != previousCluster)
            tracking += spacing;

        previousCluster = placed.cluster;
    }

    return shaped.advance + tracking;
}

Vector<int> distinctFonts(const ShapedText& shaped)
{
    auto fonts = Vector<int> {};

    for (const auto& placed: shaped.glyphs)
        if (std::find(fonts.begin(), fonts.end(), placed.key.font) == fonts.end())
            fonts.add(placed.key.font);

    return fonts;
}
} // namespace

float TextRenderer::measure(std::string_view text, const Font& font)
{
    const auto face = faceFor(font);

    return spacedAdvance(atlas->shape(text, font.variant(), face),
                         font.letterSpacing);
}

MeasuredText TextRenderer::measureWithFaces(std::string_view text, const Font& font)
{
    const auto face = faceFor(font);
    const auto shaped = atlas->shape(text, font.variant(), face);

    auto result = MeasuredText {};
    result.width = spacedAdvance(shaped, font.letterSpacing);

    for (const auto shapedFont: distinctFonts(shaped))
    {
        const auto fallback = shapedFont != 0;
        auto measured = atlas->faceMetrics(shapedFont, font.variant(), face);

        if (!fallback)
            measured.metrics = metrics(font);

        result.faces.add({std::move(measured), fallback});
    }

    return result;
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
