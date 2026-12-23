#pragma once

#include "Flatten.h"
#include "Mask.h"
#include "Path.h"

#include <cstdint>

namespace eacp::Canvas
{
struct GlyphStyle
{
    // Pixels per em.
    double size = 0.0;

    // The em of the outline's coordinates: 2048 for an outline taken at a size
    // of 2048, or the font's units per em for one in font units.
    double outlineEm = 2048.0;

    bool smoothing = false;

    // 0 to 4, from smoothingLevelOf(ink).
    int smoothingLevel = 0;
};

// The x positions within a pixel a glyph of this size is drawn at: 5 below
// 20/3 pixels, down to 1 from 100/3.
int subpixelPhases(double size);

// The origin a glyph whose pen is at `pen` is drawn from.
Point glyphOrigin(Point pen, double size);

// How much font smoothing thickens text of this sRGB colour, 0 to 4.
int smoothingLevelOf(double red, double green, double blue);

// How far smoothing moves each edge, in pixels.
double smoothingOutset(double size, int level);

// The outline, scaled to the style's size and placed at `origin`, flattened
// the way glyphs are.
Vector<Polygon>
    flattenGlyph(const Path& outline, const GlyphStyle& style, Point origin);

// Thickens flattened glyph contours by `outset` pixels, as font smoothing does.
Vector<Polygon> smoothGlyph(const Vector<Polygon>& contours, double outset);

// A glyph's coverage on a width x height bitmap, its pen at `pen`.
Mask rasterizeGlyph(
    const Path& outline, const GlyphStyle& style, Point pen, int width, int height);
} // namespace eacp::Canvas
