#include "CanvasGlyphs-Apple.h"

#include <eacp/Core/Apple/CFStrings.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace eacp::Text
{
namespace
{
constexpr auto canvasOutlineEm = 2048.0;

constexpr std::uint32_t sfntTag(char a, char b, char c, char d)
{
    return ((std::uint32_t) a << 24) | ((std::uint32_t) b << 16)
           | ((std::uint32_t) c << 8) | (std::uint32_t) d;
}

struct KnotWidth
{
    // A PostScript name, or the start of one when it ends in '-'.
    std::string_view font;

    double em;
};

constexpr auto quarterEm = 0.25;

constexpr KnotWidth knotWidths[] = {
    {".SFNS-", quarterEm},
    {"SFProText-", quarterEm},
    {"SFProDisplay-", quarterEm},
    {".NewYork-", quarterEm},
    {".AppleSystemUIFontMonospaced-Regular", 80.0 / 2048},
    {".AppleSystemUIFontMonospaced-Bold", 120.0 / 2048},
    {"SFMono-Regular", 80.0 / 2048},
    {"SFMono-Bold", 120.0 / 2048},
    {".AppleSystemUIFontRounded-Regular", 79.0 / 2048},
    {".AppleSystemUIFontRounded-Bold", 121.0 / 2048},
    {"SFProRounded-Regular", 79.0 / 2048},
    {"SFProRounded-Bold", 121.0 / 2048},
    {"Helvetica", 85.0 / 2048},
    {"Helvetica-Bold", 127.0 / 2048},
    {"HelveticaNeue", 160.0 / 2048},
    {"HelveticaNeue-Italic", 164.0 / 2048},
    {"HelveticaNeue-Medium", quarterEm},
    {"HelveticaNeue-Bold", quarterEm},
    {"HelveticaNeue-BoldItalic", quarterEm},
    {"Menlo-Regular", 83.0 / 2048},
    {"Menlo-Italic", 83.0 / 2048},
    {"Menlo-Bold", 127.0 / 2048},
    {"Menlo-BoldItalic", 127.0 / 2048},
    {"Times-Roman", 38.0 / 2048},
    {"Times-Bold", 99.0 / 2048},
    {"Times-Italic", 36.0 / 2048},
    {"Times-BoldItalic", 35.0 / 2048},
    {"Geneva", 83.0 / 2048},
    {"Monaco", 76.0 / 2048},
    {"LucidaGrande", 77.0 / 2048},
    {"LucidaGrande-Bold", 99.0 / 2048},
    {"Avenir-Book", 135.0 / 2048},
    {"Avenir-BookOblique", 135.0 / 2048},
    {"Avenir-Medium", 184.0 / 2048},
    {"Avenir-Heavy", quarterEm},
};

double knotWidthOf(CTFontRef font)
{
    CFRef<CFStringRef> copied(CTFontCopyPostScriptName(font));

    if (!copied)
        return Canvas::defaultKnotWidth;

    const auto name = Strings::toStdString(copied);

    for (const auto& known: knotWidths)
        if (name == known.font
            || (known.font.ends_with('-') && name.starts_with(known.font)))
            return known.em;

    return Canvas::defaultKnotWidth;
}

std::optional<std::uint32_t> bigEndianAt(CFDataRef data, std::uint64_t offset)
{
    if (offset + 4 > (std::uint64_t) CFDataGetLength(data))
        return std::nullopt;

    const auto* bytes = CFDataGetBytePtr(data) + offset;

    return ((std::uint32_t) bytes[0] << 24) | ((std::uint32_t) bytes[1] << 16)
           | ((std::uint32_t) bytes[2] << 8) | (std::uint32_t) bytes[3];
}

Canvas::GlyphFit fitOf(CTFontRef font)
{
    constexpr auto countOffset = 12;
    constexpr auto recordsOffset = 16;
    constexpr auto recordSize = 12;
    constexpr auto secondFitVersion = 2u;

    CFRef<CFDataRef> table(CTFontCopyTable(
        font, sfntTag('m', 'e', 't', 'a'), kCTFontTableOptionNoOptions));

    if (!table)
        return Canvas::GlyphFit::first;

    const auto count = bigEndianAt(table, countOffset).value_or(0);

    for (auto index = std::uint64_t {0}; index < count; ++index)
    {
        const auto record = recordsOffset + index * recordSize;
        const auto tag = bigEndianAt(table, record);
        const auto dataOffset = bigEndianAt(table, record + 4);
        const auto dataLength = bigEndianAt(table, record + 8);

        if (!tag || !dataOffset || !dataLength)
            break;

        if (*tag == sfntTag('a', 'p', 'p', 'l') && *dataLength >= 4
            && bigEndianAt(table, *dataOffset) == secondFitVersion)
            return Canvas::GlyphFit::second;
    }

    return Canvas::GlyphFit::first;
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
    styled.style.size = CTFontGetSize(font);
    styled.style.outlineEm = canvasOutlineEm;
    styled.style.smoothing = true;
    styled.style.zones = zonesOf(font);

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

    auto style = styleOf(font);
    style.smoothingLevel = Canvas::smoothingLevelOf(ink, ink, ink);

    auto mask =
        Canvas::rasterizeGlyph(scaled.path, style, pen, bitmap.width, bitmap.height);
    bitmap.pixels = std::move(mask.pixels);

    return true;
}
} // namespace eacp::Text
