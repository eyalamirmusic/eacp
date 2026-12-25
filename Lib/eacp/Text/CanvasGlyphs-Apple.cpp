#include "CanvasGlyphs-Apple.h"
#include "CanvasGlyphs.h"

#include <eacp/Core/Apple/CFStrings.h>

#include <optional>
#include <utility>

namespace eacp::Text
{
namespace
{
double knotWidthOf(CTFontRef font)
{
    CFRef<CFStringRef> name(CTFontCopyPostScriptName(font));

    return name ? canvasKnotWidthOf(Strings::toStdString(name))
                : Canvas::defaultKnotWidth;
}

Canvas::GlyphFit fitOf(CTFontRef font)
{
    CFRef<CFDataRef> table(
        CTFontCopyTable(font, canvasFitTable, kCTFontTableOptionNoOptions));

    if (!table)
        return Canvas::GlyphFit::first;

    return canvasFitOf({CFDataGetBytePtr(table), (int) CFDataGetLength(table)});
}

double unitsPerPixelOf(CTFontRef font)
{
    return canvasOutlineEm / CTFontGetSize(font);
}

std::optional<double> outlineTopOf(CTFontRef font, CFStringRef glyphName)
{
    const auto glyph = CTFontGetGlyphWithName(font, glyphName);

    if (glyph == 0)
        return std::nullopt;

    CFRef<CGPathRef> outline(CTFontCreatePathForGlyph(font, glyph, nullptr));

    if (!outline || CGPathIsEmpty(outline))
        return std::nullopt;

    return CGRectGetMaxY(CGPathGetPathBoundingBox(outline)) * unitsPerPixelOf(font);
}

std::optional<Canvas::GlyphZones> zonesOf(CTFontRef font)
{
    if (!CGAffineTransformIsIdentity(CTFontGetMatrix(font)))
        return std::nullopt;

    const auto xHeightTop = outlineTopOf(font, CFSTR("o"));
    const auto capTop = outlineTopOf(font, CFSTR("X"));

    if (!xHeightTop || !capTop)
        return std::nullopt;

    auto zones = Canvas::GlyphZones {};
    zones.xHeightTop = *xHeightTop;
    zones.capTop = *capTop;
    zones.fontTop =
        CGRectGetMaxY(CTFontGetBoundingBox(font)) * unitsPerPixelOf(font);
    zones.fit = fitOf(font);
    zones.knotWidth = knotWidthOf(font);

    return zones;
}

struct ScaledPath
{
    Canvas::Point at(int index, const CGPathElement& element) const
    {
        const auto& point = element.points[index];

        return {point.x * scale, point.y * scale};
    }

    static void append(void* info, const CGPathElement* element)
    {
        auto& target = *(ScaledPath*) info;
        auto& path = target.path;

        switch (element->type)
        {
            case kCGPathElementMoveToPoint:
                path.moveTo(target.at(0, *element));
                break;
            case kCGPathElementAddLineToPoint:
                path.lineTo(target.at(0, *element));
                break;
            case kCGPathElementAddQuadCurveToPoint:
                path.quadTo(target.at(0, *element), target.at(1, *element));
                break;
            case kCGPathElementAddCurveToPoint:
                path.cubicTo(target.at(0, *element),
                             target.at(1, *element),
                             target.at(2, *element));
                break;
            case kCGPathElementCloseSubpath:
                path.close();
                break;
        }
    }

    double scale = 1.0;
    Canvas::Path path;
};
} // namespace

const Canvas::GlyphStyle& CanvasGlyphs::styleOf(CTFontRef font)
{
    const auto found = styles.find(font);

    if (found != styles.end())
        return found->second.style;

    auto styled = StyledFont {};
    styled.font.reset((CTFontRef) CFRetain(font));
    styled.style = canvasStyleOf(CTFontGetSize(font), zonesOf(font));

    return styles.emplace(font, std::move(styled)).first->second.style;
}

bool CanvasGlyphs::draw(GlyphBitmap& bitmap,
                        CTFontRef font,
                        CGGlyph glyph,
                        const Canvas::Point& pen,
                        double ink)
{
    CFRef<CGPathRef> outline(CTFontCreatePathForGlyph(font, glyph, nullptr));

    if (!outline || CGPathIsEmpty(outline))
        return false;

    auto scaled = ScaledPath {};
    scaled.scale = unitsPerPixelOf(font);
    CGPathApply(outline, &scaled, ScaledPath::append);

    fillCanvasMask(bitmap, scaled.path, styleOf(font), pen, ink);

    return true;
}
} // namespace eacp::Text
