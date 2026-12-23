#pragma once

#include "Font.h"
#include "GlyphBitmap.h"

#include <eacp/Core/Utils/Pimpl.h>

#include <optional>
#include <string>
#include <string_view>

namespace eacp::Text
{
// Font 0 is the face itself; a fallback face is numbered as the source first
// meets it.
struct GlyphKey
{
    std::uint32_t glyph = 0;
    int font = 0;

    bool operator==(const GlyphKey&) const = default;
};

// x and y are device pixels from the run's pen, y upwards. cluster is the byte
// offset of the first character the glyph came from.
struct ShapedGlyph
{
    GlyphKey key;
    float x = 0.f;
    float y = 0.f;
    int cluster = 0;
};

struct ShapedRun
{
    Vector<ShapedGlyph> glyphs;
    float advance = 0.f;
};

constexpr int subpixelPhases = 4;

// The positions within a device pixel a glyph is drawn at. A pen between two
// takes the nearer, or the one to its left when floors is set.
struct SubpixelGrid
{
    int phases = subpixelPhases;
    bool floors = false;
};

// How light the text is, for a platform that thickens its strokes to suit.
enum class TextTone : std::uint8_t
{
    Dark,
    Middle,
    Light
};

// subpixelX is in device pixels, 0 <= subpixelX < 1.
struct RasterRequest
{
    float subpixelX = 0.f;
    TextTone tone = TextTone::Dark;
};

class GlyphSource
{
public:
    virtual ~GlyphSource() = default;

    virtual FontMetrics metrics(const FontVariant& variant) const = 0;

    // font is a GlyphKey's, from shape() on this source. The requested face's
    // when the source cannot tell.
    virtual FaceMetrics faceMetrics(int font, const FontVariant& variant) const;

    virtual ShapedRun shape(std::string_view text,
                            const FontVariant& variant) const = 0;

    virtual GlyphBitmap rasterize(GlyphKey glyph,
                                  const FontVariant& variant,
                                  const RasterRequest& request) const = 0;

    // Device pixels per point.
    virtual float scale() const = 0;

    virtual SubpixelGrid subpixelGrid() const { return {}; }
};

// The platform's shaper and rasterizer. Grayscale coverage, never subpixel LCD.
class GlyphRasterizer final : public GlyphSource
{
public:
    explicit GlyphRasterizer(const FontRequest& request);
    ~GlyphRasterizer() override;

    GlyphRasterizer(const GlyphRasterizer&) = delete;
    GlyphRasterizer& operator=(const GlyphRasterizer&) = delete;

    // False when the family could not be resolved and no substitute was found.
    bool isValid() const;

    // The family asked for, or the substitute the platform chose.
    std::string resolvedFamily() const;

    // In device pixels.
    FontMetrics metrics(const FontVariant& variant) const override;
    FontMetrics metrics(FontStyle style) const;

    // In device pixels.
    FaceMetrics faceMetrics(int font, const FontVariant& variant) const override;

    float scale() const override;

    SubpixelGrid subpixelGrid() const override;

    ShapedRun shape(std::string_view text,
                    const FontVariant& variant) const override;

    // Color format for a colour font's glyph; invalid when no font has it.
    GlyphBitmap rasterize(GlyphKey glyph,
                          const FontVariant& variant,
                          const RasterRequest& request) const override;

    GlyphBitmap rasterize(char32_t codepoint, FontStyle style) const;

    const FontRequest& request() const;

private:
    struct Native;
    Pimpl<Native> impl;
};

// family is the name a FontRequest resolves, not necessarily the caller's.
struct RegisteredFont
{
    std::string family;
    std::string postScriptName;
};

// Copies the bytes. Nothing when the data is not a usable font; registering a
// face again reports it as before.
std::optional<RegisteredFont> registerMemoryFont(const void* data, int size);
} // namespace eacp::Text
