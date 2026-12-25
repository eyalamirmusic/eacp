#include "Common.h"

#include <ResEmbed/ResEmbed.h>

#include <cmath>
#include <cstdint>
#include <map>
#include <string>

// The line metrics and the optical size the canvas engine takes from a font,
// expected as CoreText measures them, in Inter's variable face: an opsz axis
// from 14 to 32 and a wght axis.

using namespace nano;
using namespace eacp;
using namespace eacp::Text;

namespace CanvasFontInstanceTests
{
namespace
{
constexpr auto regular = FontVariant {400};
constexpr auto bold = FontVariant {700};

constexpr auto unitsPerEm = 2048.f;
constexpr auto measuredCharacters = "aMeo";

// In font units.
struct Extents
{
    int ascent = 0;
    int descent = 0;
    int leading = 0;
};

struct LineTables
{
    Extents hhea;
    Extents typo;
    Extents win;
    bool prefersTypo = false;
    bool hasStyleAttributes = true;
};

std::uint8_t byteAt(const std::string& font, std::size_t offset)
{
    return (std::uint8_t) font[offset];
}

int wordAt(const std::string& font, std::size_t offset)
{
    return (byteAt(font, offset) << 8) | byteAt(font, offset + 1);
}

void putWord(std::string& font, std::size_t offset, int value)
{
    font[offset] = (char) ((value >> 8) & 0xFF);
    font[offset + 1] = (char) (value & 0xFF);
}

std::size_t tableOffset(const std::string& font, std::string_view tag)
{
    constexpr auto directory = std::size_t {12};
    constexpr auto recordSize = std::size_t {16};

    for (auto index = 0; index < wordAt(font, 4); ++index)
    {
        const auto record = directory + (std::size_t) index * recordSize;

        if (std::string_view {font}.substr(record, tag.size()) == tag)
            return ((std::size_t) wordAt(font, record + 8) << 16)
                   | (std::size_t) wordAt(font, record + 10);
    }

    return std::string::npos;
}

void putExtents(std::string& font, std::size_t offset, const Extents& extents)
{
    putWord(font, offset, extents.ascent);
    putWord(font, offset + 2, extents.descent);
    putWord(font, offset + 4, extents.leading);
}

void putLineTables(std::string& font, const LineTables& tables)
{
    constexpr auto selectionOffset = 62;
    constexpr auto useTypoMetrics = 1 << 7;

    const auto hhea = tableOffset(font, "hhea");
    const auto os2 = tableOffset(font, "OS/2");
    const auto selection = wordAt(font, os2 + selectionOffset) & ~useTypoMetrics;

    putExtents(font, hhea + 4, tables.hhea);
    putExtents(font, os2 + 68, tables.typo);
    putWord(font, os2 + 74, tables.win.ascent);
    putWord(font, os2 + 76, tables.win.descent);
    putWord(font,
            os2 + selectionOffset,
            selection | (tables.prefersTypo ? useTypoMetrics : 0));
}

std::string interFont()
{
    return ResEmbed::get("InterVariable-Subset.ttf", "TextTestFonts").toString();
}

// name has five characters, as "Inter" does.
std::string registerAs(std::string font, std::string_view name)
{
    constexpr auto original = std::string_view {"Inter"};
    const auto wide = [](std::string_view ascii)
    {
        auto result = std::string {};

        for (const auto character: ascii)
        {
            result += '\0';
            result += character;
        }

        return result;
    };

    const auto from = wide(original);

    for (auto at = font.find(from); at != std::string::npos; at = font.find(from))
        font.replace(at, from.size(), wide(name));

    const auto registered = registerMemoryFont(font.data(), (int) font.size());
    const auto isRenamed = registered && registered->family.starts_with(name);
    check(isRenamed, std::string {name});

    return isRenamed ? registered->family : std::string {};
}

void hideStyleAttributes(std::string& font)
{
    constexpr auto unknownTagInSortedPlace = std::string_view {"STAU"};
    constexpr auto tag = std::string_view {"STAT"};

    font.replace(font.find(tag), tag.size(), unknownTagInSortedPlace);
}

std::string familyWith(const LineTables& tables, std::string_view name)
{
    auto font = interFont();
    putLineTables(font, tables);

    if (!tables.hasStyleAttributes)
        hideStyleAttributes(font);

    return registerAs(font, name);
}

std::string interFamily()
{
    static const auto family = registerAs(interFont(), "Eopsz");

    return family;
}

bool hasLineMetrics(const GlyphRasterizer& rasterizer, const Extents& expected)
{
    const auto metrics = rasterizer.metrics(regular);
    const auto perPixel = unitsPerEm / rasterizer.request().pixelSize();

    const auto isUnits = [&](float pixels, int units)
    { return Maths::nearlyEqual(pixels * perPixel, (float) units, 0.51f); };

    return isUnits(metrics.ascent, expected.ascent)
           && isUnits(metrics.descent, expected.descent)
           && isUnits(metrics.leading, expected.leading);
}

GlyphRasterizer rasterizerFor(const std::string& family,
                              GlyphEngine engine,
                              float pointSize,
                              float scale = 2.f)
{
    return GlyphRasterizer {{.family = family,
                             .pointSize = pointSize,
                             .scale = scale,
                             .engine = engine}};
}

void checkCanvasLineMetrics(const LineTables& tables,
                            const Extents& expected,
                            std::string_view name)
{
    if (!supportsGlyphEngine(GlyphEngine::Canvas))
        return;

    const auto family = familyWith(tables, name);

    for (const auto pointSize: {7.5f, 13.f, 40.f})
        check(hasLineMetrics(rasterizerFor(family, GlyphEngine::Canvas, pointSize),
                             expected),
              std::string {name});
}

GlyphBitmap drawn(const GlyphRasterizer& rasterizer,
                  const char* character,
                  const FontVariant& variant = regular)
{
    const auto run = rasterizer.shape(character, variant);

    return run.glyphs.empty() ? GlyphBitmap {}
                              : rasterizer.rasterize(run.glyphs[0].key, variant, {});
}

// In thousandths of the em.
struct MeasuredAdvance
{
    float shaped = 0.f;
    float rasterized = 0.f;
};

MeasuredAdvance advanceOf(const GlyphRasterizer& rasterizer,
                          const FontVariant& variant)
{
    auto result = MeasuredAdvance {};
    const auto perPixel = 1000.f / rasterizer.request().pixelSize();

    for (const auto character: std::string {measuredCharacters})
    {
        const auto text = std::string {character};

        result.shaped += rasterizer.shape(text, variant).advance * perPixel;
        result.rasterized +=
            drawn(rasterizer, text.c_str(), variant).advance * perPixel;
    }

    return result;
}

bool advancesBy(const GlyphRasterizer& rasterizer,
                const FontVariant& variant,
                float expected)
{
    constexpr auto glyphs = 4.f;
    constexpr auto roundingInPixels = 1.f / 128.f;
    const auto tolerance =
        1.f + glyphs * roundingInPixels * 1000.f / rasterizer.request().pixelSize();
    const auto advance = advanceOf(rasterizer, variant);

    return Maths::nearlyEqual(advance.shaped, expected, tolerance)
           && Maths::nearlyEqual(advance.rasterized, expected, tolerance);
}

constexpr auto hheaExtents = Extents {1900, -480, 60};
constexpr auto typoExtents = Extents {1500, -400, 300};
constexpr auto winExtents = Extents {2100, 600};
constexpr auto zeroAscent = Extents {0, -480, 60};
} // namespace

auto tHhea = test("CanvasFontInstance/lineMetricsAreTheHheaTables") = []
{
    checkCanvasLineMetrics(
        {hheaExtents, typoExtents, winExtents}, {1900, 480, 60}, "Mhhea");
};

auto tPrefersTypo =
    test("CanvasFontInstance/typoIsPreferredOnlyWithAStyleAttributesTable") = []
{
    checkCanvasLineMetrics(
        {hheaExtents, typoExtents, winExtents, true}, {1500, 400, 300}, "Mpref");
    checkCanvasLineMetrics(
        {hheaExtents, {0, -400, 300}, winExtents, true}, {2100, 600, 0}, "Mpwin");
    checkCanvasLineMetrics({hheaExtents, typoExtents, winExtents, true, false},
                           {1900, 480, 60},
                           "Mstat");
};

auto tHheaOddities =
    test("CanvasFontInstance/hheaIsTakenWhateverItsDescentAndLineGap") = []
{
    checkCanvasLineMetrics(
        {{1900, 0, 0}, typoExtents, winExtents}, {1900, 0, 0}, "Mnode");
    checkCanvasLineMetrics(
        {{1900, 480, -60}, typoExtents, winExtents}, {1900, 480, -60}, "Mnega");
};

auto tTypo = test("CanvasFontInstance/typoReplacesAnHheaWithNoAscent") = []
{
    checkCanvasLineMetrics(
        {zeroAscent, typoExtents, winExtents}, {1500, 400, 300}, "Mtypo");
};

auto tWin = test("CanvasFontInstance/winReplacesATypoWithNoAscent") = []
{
    checkCanvasLineMetrics(
        {zeroAscent, {0, -400, 300}, winExtents}, {2100, 600, 0}, "Mwind");
};

auto tPlatformMetrics =
    test("CanvasFontInstance/thePlatformsLineMetricsStayItsOwn") = []
{
    // CoreText's own are those of either engine.
    if (!supportsGlyphEngine(GlyphEngine::Canvas) || Platform::isApple())
        return;

    const auto family =
        familyWith({hheaExtents, typoExtents, winExtents, true, false}, "Mplat");

    check(hasLineMetrics(rasterizerFor(family, GlyphEngine::Platform, 512.f),
                         {1500, 400, 300}));
    check(hasLineMetrics(rasterizerFor(family, GlyphEngine::Canvas, 512.f),
                         {1900, 480, 60}));
};

auto tOpticalAdvances =
    test("CanvasFontInstance/advancesFollowThePointSizeWithinTheAxis") = []
{
    if (!supportsGlyphEngine(GlyphEngine::Canvas))
        return;

    const auto expectedAt = std::map<float, float> {{8.f, 2647.5f},
                                                    {14.f, 2647.5f},
                                                    {20.f, 2585.f},
                                                    {32.f, 2460.f},
                                                    {60.f, 2460.f}};

    for (const auto& [pointSize, expected]: expectedAt)
        for (const auto scale: {1.f, 2.f})
        {
            const auto canvas =
                rasterizerFor(interFamily(), GlyphEngine::Canvas, pointSize, scale);
            const auto found = advanceOf(canvas, regular);

            check(advancesBy(canvas, regular, expected),
                  Strings::format("{} points at {}: shaped {}, rasterized {}",
                                  pointSize,
                                  scale,
                                  found.shaped,
                                  found.rasterized));
        }
};

auto tOpticalSizeKeepsWeight =
    test("CanvasFontInstance/anOpticalSizeKeepsTheWeight") = []
{
    if (!supportsGlyphEngine(GlyphEngine::Canvas))
        return;

    const auto canvas = rasterizerFor(interFamily(), GlyphEngine::Canvas, 20.f);

    check(advancesBy(canvas, bold, 2677.f));
};

auto tOpticalOutlines =
    test("CanvasFontInstance/outlinesFollowThePointSizeNotThePixelSize") = []
{
    if (!supportsGlyphEngine(GlyphEngine::Canvas))
        return;

    constexpr auto pixelSize = 200.f;
    constexpr auto smallHeight = 1156.f / unitsPerEm * pixelSize;
    constexpr auto largeHeight = 1104.f / unitsPerEm * pixelSize;

    const auto heightAt = [&](float pointSize)
    {
        const auto canvas = rasterizerFor(
            interFamily(), GlyphEngine::Canvas, pointSize, pixelSize / pointSize);

        return (float) drawn(canvas, "e").height;
    };

    check(Maths::nearlyEqual(
        heightAt(10.f) - heightAt(100.f), smallHeight - largeHeight, 1.1f));
};
} // namespace CanvasFontInstanceTests
