#pragma once

#include "GlyphBitmap.h"

#include <eacp/Canvas/Glyph.h>
#include <eacp/Core/Apple/CFRef.h>

#include <CoreText/CoreText.h>

#include <map>

namespace eacp::Text
{
// Draws mask glyphs with eacp-canvas, from the outlines of the font CoreText
// would draw with.
class CanvasGlyphs
{
public:
    // Fills the bitmap's pixels, its pen in pixels from the bottom left and ink
    // a grey level from 0 to 1. False, with nothing drawn, when the glyph has
    // no outline.
    bool draw(GlyphBitmap& bitmap,
              CTFontRef font,
              CGGlyph glyph,
              const Canvas::Point& pen,
              double ink);

private:
    struct StyledFont
    {
        CFRef<CTFontRef> font;
        Canvas::GlyphStyle style;
    };

    const Canvas::GlyphStyle& styleOf(CTFontRef font);

    std::map<CTFontRef, StyledFont> styles;
};
} // namespace eacp::Text
