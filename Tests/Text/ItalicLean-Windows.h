#pragma once

#include "Common.h"

#include <cmath>

// Measures how far an "I" leans, in faces that Windows installs.
namespace ItalicLeanWindows
{
inline constexpr const char* variableFamilies[] = {"Bahnschrift",
                                                   "Segoe UI Variable Text"};
inline constexpr const char* familiesWithItalicFaces[] = {"Arial", "Segoe UI"};
inline constexpr int weights[] = {400, 500, 700, 900};

inline eacp::Text::GlyphBitmap
    drawnStem(const eacp::Text::GlyphRasterizer& rasterizer,
              const eacp::Text::FontVariant& variant)
{
    const auto run = rasterizer.shape("I", variant);

    return run.glyphs.empty() ? eacp::Text::GlyphBitmap {}
                              : rasterizer.rasterize(run.glyphs[0].key, variant, {});
}

inline double inkOf(const eacp::Text::GlyphBitmap& bitmap)
{
    auto total = 0.0;

    for (const auto coverage: bitmap.pixels)
        total += coverage / 255.0;

    return total;
}

inline int leftEdgeOf(const eacp::Text::GlyphBitmap& bitmap, int row)
{
    for (auto column = 0; column < bitmap.width; ++column)
        if (bitmap.pixels[row * bitmap.bytesPerRow() + column] > 127)
            return column;

    return -1;
}

inline double leanInDegrees(const eacp::Text::GlyphBitmap& bitmap)
{
    const auto top = bitmap.height / 5;
    const auto bottom = bitmap.height - 1 - top;

    if (bottom <= top)
        return 0.0;

    const auto shift = leftEdgeOf(bitmap, top) - leftEdgeOf(bitmap, bottom);

    return std::atan2((double) shift, (double) (bottom - top)) * 180.0
           / eacp::Maths::pi;
}

inline void checkBoldItalicIsHeavier(const eacp::Text::GlyphRasterizer& rasterizer,
                                     const char* family)
{
    if (!hasFamily(rasterizer, family))
        return;

    const auto regular = inkOf(drawnStem(rasterizer, {400, true}));
    const auto bold = inkOf(drawnStem(rasterizer, {700, true}));

    nano::check(
        regular > 0.0 && bold > regular * 1.2,
        eacp::Strings::format(
            "{}: ink {} regular italic, {} bold italic", family, regular, bold));
}

inline void checkLeaningMovesNoAdvance(const eacp::Text::GlyphRasterizer& rasterizer,
                                       const char* family)
{
    if (!hasFamily(rasterizer, family))
        return;

    for (const auto weight: weights)
    {
        const auto upright = rasterizer.shape("Hamburg fonts", {weight});
        const auto italic = rasterizer.shape("Hamburg fonts", {weight, true});

        nano::check(eacp::Maths::nearlyEqual(italic.advance, upright.advance, 0.01f),
                    eacp::Strings::format("{} at {}: {} upright, {} italic",
                                          family,
                                          weight,
                                          upright.advance,
                                          italic.advance));
    }
}

inline void
    checkWithheldItalicIsUpright(const eacp::Text::GlyphRasterizer& rasterizer,
                                 const char* family)
{
    if (!hasFamily(rasterizer, family))
        return;

    for (const auto weight: weights)
    {
        const auto withheld = drawnStem(rasterizer, {weight, true, false});

        nano::check(!withheld.isEmpty() && std::abs(leanInDegrees(withheld)) < 1.0);
    }
}

inline void
    checkFallbackKeepsItsOwnFace(const eacp::Text::GlyphRasterizer& rasterizer,
                                 const char* family)
{
    if (!hasFamily(rasterizer, family))
        return;

    const auto run = rasterizer.shape(utf8Of({U'I', 0x65E5}), {400, true});

    nano::check(run.glyphs.size() == 2);

    if (run.glyphs.size() == 2)
        nano::check(run.glyphs[0].key.font == 0 && run.glyphs[1].key.font != 0);
}
} // namespace ItalicLeanWindows
