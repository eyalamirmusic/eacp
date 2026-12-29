#pragma once

#include "GlyphRasterizer.h"
#include "GlyphRenderer.h"

#include <cstdint>
#include <functional>
#include <memory>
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

// Texels of an atlas texture, one to a device pixel, and the device pixel of the
// first, y downwards.
struct GlyphMask
{
    int sourceLeft = 0;
    int sourceTop = 0;
    int width = 0;
    int height = 0;
    int left = 0;
    int top = 0;
};

// `atlas` holds masks in R8Unorm or colour glyphs in RGBA8Unorm, of straight alpha,
// as `format` says.
using DrawGlyphMasks =
    std::function<void(const std::shared_ptr<const GPU::Texture>& atlas,
                       GlyphFormat format,
                       Span<const GlyphMask> masks)>;

SnappedPen snapPen(Graphics::Point pen, float scale, const SubpixelGrid& grid = {});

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

    // Call before begin(): a change rebuilds the atlas.
    void setGlyphEngine(GlyphEngine newEngine);
    constexpr GlyphEngine glyphEngine() const { return engine; }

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

    // Uploads the glyphs drawGlyph would draw and hands them over in order, a call
    // for each run of masks or of colour glyphs. More calls where the atlas cannot
    // hold them together; an atlas keeps their texels while its pointer is held.
    // With no pass open.
    void drawMasks(const Vector<PlacedGlyph>& glyphsToDraw,
                   const Graphics::Color& color,
                   Graphics::Point offset,
                   const DrawGlyphMasks& draw);

    // Ticks when the atlas is cleared, invalidating any GlyphSlot a caller kept.
    std::uint32_t generation() const;

    float measure(std::string_view text, FontStyle style = FontStyle::Regular);
    float measure(std::string_view text, const Font& font);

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
                 bool emit,
                 Vector<PlacedGlyph>* into = nullptr);

    struct SnappedGlyph;

    SnappedGlyph snapGlyph(Graphics::Point pen,
                           GlyphKey key,
                           const FontVariant& variant,
                           int face,
                           const Graphics::Color& color);

    void drawMaskRange(Span<const PlacedGlyph> range,
                       const Graphics::Color& color,
                       Graphics::Point offset,
                       const DrawGlyphMasks& draw);

    void collectMasks(Span<const PlacedGlyph> range,
                      const Graphics::Color& color,
                      Graphics::Point offset);

    void drawCollectedMasks(const DrawGlyphMasks& draw);

    void queueGlyph(Graphics::Point pen,
                    GlyphKey key,
                    const FontVariant& variant,
                    int face,
                    const Graphics::Color& color);

    Font defaultFont;
    float builtAtScale = 0.0f;
    GlyphEngine engine = GlyphEngine::Platform;

    Graphics::Point viewportSize {0.0f, 0.0f};
    float deviceScale = 1.0f;
    int sampleCount = 1;

    GPUWidgets::CoverageClip clip;
    const GPU::Texture* clipAtlas = nullptr;
    Graphics::Rect clipOpaqueUV;

    OwningPointer<GlyphAtlas> atlas;
    std::optional<GlyphRenderer> glyphs;

    // Neighbours of one format among collectedMasks, from the end of the run before.
    struct GlyphRun
    {
        GlyphFormat format = GlyphFormat::Mask;
        int end = 0;
    };

    Vector<GlyphMask> collectedMasks;
    Vector<GlyphRun> collectedRuns;
};
} // namespace eacp::Text
