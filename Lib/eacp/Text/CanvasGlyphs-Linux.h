#pragma once

#include "CanvasGlyphs.h"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <cstdint>
#include <map>

namespace eacp::Text::LinuxText
{
// The styles a face lacks, made from its outlines.
struct LinuxSyntheticStyles
{
    void applyTo(FT_Outline& outline, float pixelsPerEm) const;

    // x moved per unit of height.
    float shear = 0.f;

    // Fraction of the em.
    float boldRatio = 0.f;
};

struct LinuxCanvasFace
{
    FT_Face face = nullptr;
    float pixelSize = 0.f;
    LinuxSyntheticStyles synthetic;
};

FontMetrics
    linuxCanvasMetricsOf(FT_Face face, float pixelSize, const FontMetrics& platform);

// Draws mask glyphs with eacp-canvas from FreeType's outlines. Every face
// drawn must outlive it, and calls take the font system's mutex.
class LinuxCanvasGlyphs
{
public:
    // False, with nothing drawn, when the glyph has no outline.
    bool draw(GlyphBitmap& bitmap,
              const LinuxCanvasFace& face,
              std::uint32_t glyph,
              const RasterRequest& request);

private:
    struct StyledFace
    {
        // Owned by the face, null when it cannot be scaled.
        FT_Size outlineSize = nullptr;

        Canvas::GlyphStyle style;
    };

    const StyledFace& styledFaceOf(const LinuxCanvasFace& face);

    std::map<FT_Face, StyledFace> styledFaces;
};
} // namespace eacp::Text::LinuxText
