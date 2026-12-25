#pragma once

#include "GlyphBitmap.h"
#include "GlyphRasterizer.h"

#include <eacp/Canvas/Glyph.h>

#include <cstdint>
#include <optional>
#include <string_view>

namespace eacp::Text
{
// The em outlines and zones are given in.
inline constexpr auto canvasOutlineEm = 2048.0;

constexpr std::uint32_t sfntTag(char a, char b, char c, char d)
{
    return ((std::uint32_t) a << 24) | ((std::uint32_t) b << 16)
           | ((std::uint32_t) c << 8) | (std::uint32_t) d;
}

inline constexpr auto canvasFitTable = sfntTag('m', 'e', 't', 'a');

// The grey level, 0 to 1, text of this tone is drawn as.
constexpr double inkOf(TextTone tone)
{
    switch (tone)
    {
        case TextTone::Dark:
            return 0.0;
        case TextTone::Middle:
            return 0.5;
        case TextTone::Light:
            return 1.0;
    }

    return 0.0;
}

double canvasKnotWidthOf(std::string_view postScriptName);

// From the bytes of the font's canvasFitTable, empty when it has none.
Canvas::GlyphFit canvasFitOf(Span<const std::uint8_t> metaTable);

inline constexpr auto fontHeaderTable = sfntTag('h', 'e', 'a', 'd');
inline constexpr auto horizontalHeaderTable = sfntTag('h', 'h', 'e', 'a');
inline constexpr auto windowsMetricsTable = sfntTag('O', 'S', '/', '2');
inline constexpr auto styleAttributesTable = sfntTag('S', 'T', 'A', 'T');

// The bytes of a font's tables, each empty when it has none.
struct LineMetricTables
{
    Span<const std::uint8_t> fontHeader;
    Span<const std::uint8_t> horizontalHeader;
    Span<const std::uint8_t> windowsMetrics;
    Span<const std::uint8_t> styleAttributes;
};

// The platform's metrics with CoreText's ascent, descent and leading, or as
// they are when the font lacks either header.
FontMetrics withCanvasLineMetrics(const FontMetrics& platform,
                                  const LineMetricTables& tables,
                                  float pixelSize);

Canvas::GlyphStyle canvasStyleOf(double pixelSize,
                                 const std::optional<Canvas::GlyphZones>& zones);

// Fraction of the em a made bold widens stems by.
inline constexpr auto syntheticBoldRatio = 0.02f;

// The styles a face lacks, made from its outlines.
struct SyntheticStyles
{
    bool bold = false;
    bool italic = false;
};

// An outline of canvasOutlineEm in those styles.
Canvas::Path withSyntheticStyles(const Canvas::Path& outline,
                                 const SyntheticStyles& styles);

// Fills a bitmap whose width and height are set, its pen in pixels from the
// bottom left.
void fillCanvasMask(GlyphBitmap& bitmap,
                    const Canvas::Path& outline,
                    const Canvas::GlyphStyle& style,
                    const Canvas::Point& pen,
                    double ink);

// In pixels, of the ink's width and height and of the em.
inline constexpr auto largestCanvasMaskSide = 16384;

constexpr bool isCanvasMaskSide(double pixels)
{
    return pixels > 0.0 && pixels <= largestCanvasMaskSide;
}

// Sizes and places the bitmap to hold all of the ink within an empty border,
// then fills it. False, with nothing drawn, when the outline has no area; true,
// the bitmap left empty, for a size of 0 or below, NaN or past the largest side.
bool drawCanvasMask(GlyphBitmap& bitmap,
                    const Canvas::Path& outline,
                    const Canvas::GlyphStyle& style,
                    const RasterRequest& request);
} // namespace eacp::Text
