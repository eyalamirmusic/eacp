#pragma once

#include "Flatten.h"
#include "Mask.h"
#include "Path.h"

#include <cstdint>
#include <optional>

namespace eacp::Canvas
{
// CoreText's vertical fits. `second` is for a font whose `meta` table has an
// `appl` entry starting 00 00 00 02, `first` for any other.
enum class GlyphFit
{
    first,
    second
};

// A fraction of the em.
inline constexpr auto defaultKnotWidth = 83.6 / 2048;

// The heights CoreText fits glyphs to, in the outline's units: the tops of the
// glyphs named "o" and "X", and the top of the font's bounding box.
struct GlyphZones
{
    double xHeightTop = 0.0;
    double capTop = 0.0;
    double fontTop = 0.0;

    GlyphFit fit = GlyphFit::first;

    // The second fit's distance from the baseline and from the cap height to
    // the nearest bend of its map, as a fraction of the em.
    double knotWidth = defaultKnotWidth;
};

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

    // Without zones, glyphs are never fitted to the pixel grid.
    std::optional<GlyphZones> zones;
};

// A font's zones in pixels above the baseline, as outlined, with how much
// smoothing thickens them and the whole pixels their thickened tops move to; a
// cap height left unfitted keeps its thickened height.
struct FittedZones
{
    double xHeight = 0.0;
    double capHeight = 0.0;
    double fontTop = 0.0;
    double thickening = 0.0;
    double fittedXHeight = 0.0;
    double fittedCapHeight = 0.0;

    // Heights up to `lowerKnot` never move; those from `upperKnot` to
    // `capHeight` move with the cap height.
    double lowerKnot = 0.0;
    double upperKnot = 0.0;
};

// Whether CoreText fits glyphs of this many pixels per em: whole sizes 7 to 18.
bool isFittedSize(double size);

// The first fit of zone heights in pixels, for a glyph of `size` pixels per em
// whose smoothing thickens it by `thickening` (twice the outset, 0 unsmoothed).
FittedZones fitZones(double xHeight,
                     double capHeight,
                     double fontTop,
                     double size,
                     double thickening = 0.0);

// The second fit, with `thickening` as in the first. Zones too close to each
// other or to the baseline stay unfitted.
FittedZones fitZonesSecond(double xHeight,
                           double capHeight,
                           double fontTop,
                           double size,
                           double knotWidth = defaultKnotWidth,
                           double thickening = 0.0);

// The zones fitted for the style, or nullopt when its glyphs are not fitted.
std::optional<FittedZones> fittedZonesFor(const GlyphStyle& style);

// Where the fit moves a height `y` pixels above the baseline of the outline
// before smoothing: a piecewise-linear map shared by every glyph of the font
// and size.
double fitHeight(const FittedZones& zones, double y);

// The x positions within a pixel a glyph of this size is drawn at: 5 below
// 20/3 pixels, down to 1 from 100/3.
int subpixelPhases(double size);

// The origin a glyph whose pen is at `pen` is drawn from.
Point glyphOrigin(Point pen, double size);

// How much font smoothing thickens text of this sRGB colour, 0 to 4.
int smoothingLevelOf(double red, double green, double blue);

// How far smoothing moves each edge, in pixels.
double smoothingOutset(double size, int level);

// The outline, scaled to the style's size, placed at `origin` and flattened
// the way glyphs are, neither fitted nor smoothed.
Vector<Polygon>
    flattenGlyph(const Path& outline, const GlyphStyle& style, Point origin);

// Thickens flattened glyph contours by `outset` pixels, as font smoothing does.
Vector<Polygon> smoothGlyph(const Vector<Polygon>& contours, double outset);

// The contours a glyph fills: flattened, smoothed when the style asks, and
// fitted at fitted sizes. None for a size or em that is 0, below, infinite or
// NaN, for an origin or outline with a NaN or infinite coordinate, or when a
// contour's point overflows to one.
Vector<Polygon>
    glyphContours(const Path& outline, const GlyphStyle& style, Point origin);

// A glyph's coverage on a width x height bitmap, its pen at `pen`.
Mask rasterizeGlyph(
    const Path& outline, const GlyphStyle& style, Point pen, int width, int height);
} // namespace eacp::Canvas
