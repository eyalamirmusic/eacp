#pragma once

#include "GlyphRasterizer.h"
#include "GlyphRenderer.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace eacp::Text
{
class GlyphAtlas;

// One glyph a layout placed, in the caller's points. Survives an atlas clear.
struct PlacedGlyph
{
    // x at the glyph's left edge, y on the baseline.
    Graphics::Point pen;

    Graphics::Rect destination;

    GlyphKey key;
    FontVariant variant;
    int face = 0;
    bool colored = false;
};

// A pen on the device: whole pixel x and baseline y, and the subpixel phase of x.
struct SnappedPen
{
    int x = 0;
    int y = 0;
    int phase = 0;
};

SnappedPen
    snapPen(Graphics::Point pen, float scale, const SubpixelGrid& grid = {});

// In points. fallback is false for the face asked for.
struct MeasuredFace
{
    FaceMetrics face;
    bool fallback = false;
};

// Each face that drew a glyph once, in visual order; none for empty text.
struct MeasuredText
{
    float width = 0.f;
    Vector<MeasuredFace> faces;
};

// Lays out and draws strings through its own atlas and glyph renderer.
// See README.md for per-frame usage.
class TextRenderer
{
public:
    explicit TextRenderer(float pointSizeToUse = 13.0f,
                          std::string familyToUse = defaultMonospaceFamily());
    ~TextRenderer();

    TextRenderer(const TextRenderer&) = delete;
    TextRenderer& operator=(const TextRenderer&) = delete;

    // Size in points, scale in device pixels per point. A changed scale
    // rebuilds the atlas.
    void setViewport(Graphics::Point size, float scale);

    // The sample count of the pass flush() draws into; 1 by default.
    void setSampleCount(int count);

    void setFont(const Font& font);
    constexpr const Font& getFont() const { return defaultFont; }

    void setPointSize(float pointSizeToUse);
    constexpr float pointSize() const { return defaultFont.pointSize; }

    // Metrics are in logical points.
    float lineHeight();
    float lineHeight(const Font& font);

    float ascent();
    float ascent(const Font& font);

    // Positive, without the leading.
    float descent();
    float descent(const Font& font);

    FontMetrics metrics();
    FontMetrics metrics(const Font& font);

    // Queues the string with its pen at baselineLeft. Returns the advance.
    float draw(std::string_view text,
               Graphics::Point baselineLeft,
               const Graphics::Color& color,
               FontStyle style = FontStyle::Regular);

    float draw(std::string_view text,
               Graphics::Point baselineLeft,
               const Graphics::Color& color,
               const Font& font);

    // Appends each drawable glyph to `into` instead of queueing it; needs no
    // begin(). Returns the advance.
    float layoutInto(Vector<PlacedGlyph>& into,
                     std::string_view text,
                     Graphics::Point baselineLeft,
                     const Font& font);

    // Queues a glyph from layoutInto, moved by offset before it is snapped.
    void drawGlyph(const PlacedGlyph& glyph,
                   const Graphics::Color& color,
                   Graphics::Point offset = {});

    // Whether anything was ever drawn, laid out or measured.
    bool hasBeenUsed() const { return used; }

    // Ticks when the atlas is cleared, invalidating any GlyphSlot a caller kept.
    std::uint32_t generation() const;

    float measure(std::string_view text, FontStyle style = FontStyle::Regular);
    float measure(std::string_view text, const Font& font);

    // measure()'s width, with the faces the text is drawn in.
    MeasuredText measureWithFaces(std::string_view text, const Font& font);

    void begin();

    // See GlyphRenderer::setClip. Kept across begin() until changed; an empty
    // clip or clearClip() draws unclipped.
    void setClip(const GPUWidgets::CoverageClip& clip,
                 const GPU::Texture& coverageAtlas,
                 const Graphics::Rect& opaqueUV);

    void clearClip();

    // Submits everything queued since begin(). Call before the pass samples the
    // atlas.
    void flush(GPU::RenderPass& pass);

private:
    void rebuildIfNeeded();

    int faceFor(const Font& font);

    float layout(std::string_view text,
                 Graphics::Point pen,
                 const Graphics::Color& color,
                 const Font& font,
                 Vector<PlacedGlyph>* into = nullptr);

    void queueGlyph(Graphics::Point pen,
                    GlyphKey key,
                    const FontVariant& variant,
                    int face,
                    const Graphics::Color& color);

    Font defaultFont;
    float builtAtScale = 0.0f;
    bool used = false;

    Graphics::Point viewportSize {0.0f, 0.0f};
    float deviceScale = 1.0f;
    int sampleCount = 1;

    GPUWidgets::CoverageClip clip;
    const GPU::Texture* clipAtlas = nullptr;
    Graphics::Rect clipOpaqueUV;

    OwningPointer<GlyphAtlas> atlas;
    std::optional<GlyphRenderer> glyphs;
};
} // namespace eacp::Text
