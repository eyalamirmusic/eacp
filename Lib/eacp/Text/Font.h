#pragma once

#include <cstdint>
#include <string>

namespace eacp::Text
{
enum class FontStyle : std::uint8_t
{
    Regular = 0,
    Bold = 1,
    Italic = 2,
    BoldItalic = 3
};

constexpr FontStyle toFontStyle(bool bold, bool italic)
{
    return static_cast<FontStyle>((bold ? 1 : 0) | (italic ? 2 : 0));
}

constexpr bool isBold(FontStyle style)
{
    return (static_cast<std::uint8_t>(style) & 1) != 0;
}

constexpr bool isItalic(FontStyle style)
{
    return (static_cast<std::uint8_t>(style) & 2) != 0;
}

// weight is on CSS's 100 to 900 scale. With synthesizeItalic false, an italic
// asked of a family with no italic face is drawn upright.
struct FontVariant
{
    int weight = 400;
    bool italic = false;
    bool synthesizeItalic = true;

    bool operator==(const FontVariant&) const = default;
};

// Degrees clockwise from upright.
constexpr float syntheticItalicAngle = 14.f;

constexpr bool wantsSyntheticItalic(const FontVariant& variant, bool faceIsItalic)
{
    return variant.italic && variant.synthesizeItalic && !faceIsItalic;
}

constexpr bool withholdsSyntheticItalic(const FontVariant& variant)
{
    return variant.italic && !variant.synthesizeItalic;
}

constexpr FontVariant variantOf(FontStyle style)
{
    return {isBold(style) ? 700 : 400, isItalic(style)};
}

constexpr FontStyle styleOf(const FontVariant& variant)
{
    return toFontStyle(variant.weight >= 600, variant.italic);
}

// The nearest of the nine CSS weights.
constexpr int weightClass(int weight)
{
    const auto clamped = weight < 100 ? 100 : weight > 900 ? 900 : weight;

    return (clamped + 50) / 100 * 100;
}

constexpr int faceKeyOf(const FontVariant& variant)
{
    return weightClass(variant.weight) * 4 + (variant.italic ? 1 : 0)
           + (withholdsSyntheticItalic(variant) ? 2 : 0);
}

// The platform's stock fixed-pitch face; on the web, the embedded one.
const char* defaultMonospaceFamily();

// What rasterizes mask glyphs. An engine the platform does not support draws as
// Platform; see supportsGlyphEngine.
enum class GlyphEngine : std::uint8_t
{
    // CoreText, DirectWrite, FreeType or android.graphics.
    Platform,

    // eacp-canvas on the CPU, with CoreGraphics' coverage and smoothing.
    Canvas
};

// pointSize is in logical points, scale in device pixels per point.
struct FontRequest
{
    std::string family = defaultMonospaceFamily();
    float pointSize = 13.f;
    float scale = 1.f;
    GlyphEngine engine = GlyphEngine::Platform;

    constexpr float pixelSize() const { return pointSize * scale; }
};

bool supportsGlyphEngine(GlyphEngine engine);

// Whether glyphs take CoreGraphics' subpixel positions and text tones.
bool drawsAsCoreGraphics(GlyphEngine engine);

// A face in logical points, independent of the device scale.
struct Font
{
    std::string family = defaultMonospaceFamily();
    float pointSize = 13.f;
    FontStyle style = FontStyle::Regular;

    // CSS's 100 to 900 scale; zero takes 400 or 700 from the style.
    int weight = 0;

    bool synthesizeItalic = true;

    // Points added between clusters, not after the last; negative tightens.
    float letterSpacing = 0.f;

    constexpr FontVariant variant() const
    {
        return {weight > 0 ? weightClass(weight) : (isBold(style) ? 700 : 400),
                isItalic(style),
                synthesizeItalic};
    }
};

// In points.
constexpr float faceSizeTolerance = 0.01f;

constexpr bool sameFace(const Font& a, const Font& b)
{
    return a.family == b.family
           && (a.pointSize - b.pointSize) * (a.pointSize - b.pointSize)
                  < faceSizeTolerance * faceSizeTolerance;
}

// Device pixels; the three vertical distances are positive.
struct FontMetrics
{
    float ascent = 0.f;
    float descent = 0.f;
    float leading = 0.f;

    // The advance of 'M'.
    float advance = 0.f;

    constexpr float lineHeight() const { return ascent + descent + leading; }
};
} // namespace eacp::Text
