#include "Common.h"

#include <eacp/Core/Utils/Strings.h>

#include <cmath>

// Shaping through the real platform: CTLine on Apple, IDWriteTextLayout on
// Windows. Like the rasterizer tests these cannot assert exact numbers - that
// would test the font vendor's kerning table - so they assert what the seam
// promises: a kerned pair is narrower than its glyphs, a ligature is one
// glyph, clusters map back to bytes, fallback reaches another face, and a
// weight the family has draws differently from its neighbours. Self-skips
// when a family is not on the machine.

using namespace nano;
using namespace eacp;
using namespace eacp::Text;

namespace
{
// The web's faces are the two it embeds, DejaVu's.
constexpr bool hasDejaVu()
{
    return Platform::isLinux() || Platform::isWeb();
}

// A proportional face all three platforms ship, with kerning pairs.
constexpr const char* proportionalFamily()
{
    if constexpr (Platform::isWindows())
        return "Arial";
    else if constexpr (hasDejaVu())
        return "DejaVu Sans";
    else
        return "Helvetica";
}

// A face that ligates "fi".
constexpr const char* ligatingFamily()
{
    if constexpr (Platform::isWindows())
        return "Calibri";
    else if constexpr (hasDejaVu())
        return "DejaVu Sans";
    else
        return "Helvetica";
}

// A family, and a codepoint it lacks that another face on the machine draws:
// Han, wherever there is a CJK face to fall back to, and on the web, which
// has none, Hebrew, which DejaVu Sans has and DejaVu Sans Mono does not.
constexpr const char* fallbackFamily()
{
    if constexpr (Platform::isWeb())
        return "DejaVu Sans Mono";
    else
        return proportionalFamily();
}

constexpr const char* fallbackCodepoint()
{
    if constexpr (Platform::isWeb())
        return "\xd7\x90";
    else
        return "\xe6\xbc\xa2";
}

// Whether the weighted family has a face lighter than its regular one.
constexpr bool hasLightFace()
{
    return !Platform::isWeb();
}

// A family whose design changes with the size it is set at: a variable face
// with an optical-size axis, which the platform reads off the font's own
// size. Apple's system UI face has one; so does Segoe UI Variable. No Linux
// distribution ships one as standard, so the test may skip itself there.
constexpr const char* opticallySizedFamily()
{
    if constexpr (Platform::isWindows())
        return "Segoe UI Variable";
    else if constexpr (hasDejaVu())
        return "Inter";
    else
        return ".AppleSystemUIFont";
}

// A family with a light face as well as a bold one.
constexpr const char* weightedFamily()
{
    if constexpr (Platform::isWindows())
        return "Segoe UI";
    else if constexpr (hasDejaVu())
        return "DejaVu Sans";
    else
        return "Helvetica Neue";
}

FontRequest requestFor(const char* family, float pointSize = 32.f)
{
    return {.family = family, .pointSize = pointSize, .scale = 1.f};
}

long long ink(const GlyphBitmap& bitmap)
{
    long long total = 0;

    for (const auto value: bitmap.pixels)
        total += value;

    return total;
}
} // namespace

auto tKernedPairIsNarrower = test("Shaping/kernedPairIsNarrowerThanItsGlyphs") = []
{
    const auto rasterizer = GlyphRasterizer {requestFor(proportionalFamily())};

    if (!hasFamily(rasterizer, proportionalFamily()))
        return;

    const auto pair = rasterizer.shape("AV", {});
    const auto a = rasterizer.shape("A", {});
    const auto v = rasterizer.shape("V", {});

    check(pair.glyphs.size() == 2);
    check(pair.advance > 0.f);
    check(pair.advance < a.advance + v.advance - 0.1f);

    // The second glyph sits where the kerning put it, not at A's advance.
    check(pair.glyphs[1].x < a.advance - 0.1f);
};

auto tLigatureIsOneGlyph = test("Shaping/ligatureIsOneGlyph") = []
{
    const auto rasterizer = GlyphRasterizer {requestFor(ligatingFamily())};

    if (!hasFamily(rasterizer, ligatingFamily()))
        return;

    const auto fi = rasterizer.shape("fi", {});

    check(fi.glyphs.size() == 1);
    check(fi.glyphs[0].cluster == 0);
    check(fi.advance > 0.f);

    const auto bitmap = rasterizer.rasterize(fi.glyphs[0].key, {}, {});
    check(bitmap.valid && !bitmap.isEmpty());
};

auto tClustersMapToBytes = test("Shaping/clustersAreByteOffsets") = []
{
    const auto rasterizer = GlyphRasterizer {requestFor(proportionalFamily())};

    if (!hasFamily(rasterizer, proportionalFamily()))
        return;

    const auto ascii = rasterizer.shape("ab", {});
    check(ascii.glyphs.size() == 2);
    check(ascii.glyphs[0].cluster == 0);
    check(ascii.glyphs[1].cluster == 1);

    // e-acute is two bytes; whatever it shapes to starts at byte 1.
    const auto accented = rasterizer.shape("a\xc3\xa9", {});
    check(accented.glyphs.size() >= 2);
    check(accented.glyphs[0].cluster == 0);
    check(accented.glyphs[1].cluster == 1);
    check(accented.advance > ascii.glyphs[1].x);
};

// Han, Hiragana and Cyrillic are not in Helvetica or Arial; the shaper
// reaches another face for them and names it, and the glyph rasterizes from
// that face.
auto tFallbackRunsAreNumbered = test("Shaping/fallbackFacesAreNumbered") = []
{
    const auto rasterizer = GlyphRasterizer {requestFor(fallbackFamily())};

    if (!hasFamily(rasterizer, fallbackFamily()))
        return;

    const auto missing = std::string {fallbackCodepoint()};
    const auto run = rasterizer.shape("a" + missing + "z", {});

    check(run.glyphs.size() == 3);
    check(run.glyphs[0].key.font == 0);
    check(run.glyphs[1].key.font != 0);
    check(run.glyphs[2].key.font == 0);
    check(run.glyphs[1].cluster == 1);
    check(run.glyphs[2].cluster == 1 + (int) missing.size());

    const auto fallback = rasterizer.rasterize(run.glyphs[1].key, {}, {});
    check(fallback.valid);
    check(!fallback.isEmpty());
    check(fallback.advance > 0.f);

    // Met again, the same face gets the same number.
    const auto again = rasterizer.shape(missing, {});
    check(again.glyphs.size() == 1);
    check(again.glyphs[0].key.font == run.glyphs[1].key.font);
};

auto tFaceMetrics = test("Shaping/fallbackFacesReportTheirOwnMetrics") = []
{
    const auto small = GlyphRasterizer {requestFor(fallbackFamily(), 32.f)};
    const auto large = GlyphRasterizer {requestFor(fallbackFamily(), 64.f)};

    if (!hasFamily(small, fallbackFamily()))
        return;

    const auto requested = small.faceMetrics(0, {});

    check(requested.family == small.resolvedFamily());
    check(requested.metrics.ascent == small.metrics(FontVariant {}).ascent);
    check(requested.metrics.descent == small.metrics(FontVariant {}).descent);
    check(small.faceMetrics(1000, {}).family == requested.family,
          "a font the source never numbered is answered for as the requested one");

    const auto fallbackOf = [](const GlyphRasterizer& rasterizer)
    {
        const auto run = rasterizer.shape(fallbackCodepoint(), {});

        return rasterizer.faceMetrics(run.glyphs[0].key.font, {});
    };

    const auto fallback = fallbackOf(small);
    const auto doubled = fallbackOf(large);

    check(!fallback.family.empty());
    check(fallback.family != requested.family);
    check(fallback.metrics.ascent > 0.f);
    check(fallback.metrics.ascent != requested.metrics.ascent
          || fallback.metrics.descent != requested.metrics.descent
          || fallback.metrics.advance != requested.metrics.advance);

    check(doubled.family == fallback.family);
    check(Maths::nearlyEqual(
        doubled.metrics.ascent, fallback.metrics.ascent * 2.f, 0.1f));
    check(Maths::nearlyEqual(
        doubled.metrics.descent, fallback.metrics.descent * 2.f, 0.1f));
};

auto tMeasuredFaces = test("Shaping/rendererMeasuresTheFacesUsed") = []
{
    const auto rasterizer = GlyphRasterizer {requestFor(fallbackFamily())};

    if (!hasFamily(rasterizer, fallbackFamily()))
        return;

    const auto font = Font {fallbackFamily(), 32.f};
    const auto missing = std::string {fallbackCodepoint()};
    const auto mixed = "a" + missing + "z" + missing;

    auto renderer = TextRenderer {32.f, fallbackFamily()};
    renderer.setViewport({320.f, 64.f}, 1.f);

    const auto atOne = renderer.measureWithFaces(mixed, font);

    check(atOne.width == renderer.measure(mixed, font));
    check(atOne.faces.size() == 2, "each face is listed once");
    check(!atOne.faces[0].fallback);
    check(atOne.faces[1].fallback);

    const auto alone = renderer.measureWithFaces(missing, font);

    check(alone.faces.size() == 1);
    check(alone.faces[0].fallback);
    check(renderer.measureWithFaces("", font).faces.empty());

    renderer.setViewport({320.f, 64.f}, 2.f);

    const auto atTwo = renderer.measureWithFaces(mixed, font);

    check(atTwo.faces.size() == 2);
    check(Maths::nearlyEqual(atTwo.faces[1].face.metrics.ascent,
                             atOne.faces[1].face.metrics.ascent,
                             0.1f),
          "metrics are in points whatever the scale");
};

auto tWeightsDrawDifferently =
    test("Shaping/weightsTheFamilyHasDrawDifferently") = []
{
    const auto rasterizer = GlyphRasterizer {requestFor(weightedFamily())};

    if (!hasFamily(rasterizer, weightedFamily()))
        return;

    const auto at = [&](int weight)
    {
        const auto run = rasterizer.shape("H", {weight, false});

        return run.glyphs.empty()
                   ? GlyphBitmap {}
                   : rasterizer.rasterize(run.glyphs[0].key, {weight, false}, {});
    };

    const auto light = at(300);
    const auto regular = at(400);
    const auto bold = at(700);

    check(light.valid && regular.valid && bold.valid);
    check(ink(regular) < ink(bold));

    if constexpr (hasLightFace())
        check(ink(light) < ink(regular));

    // 650 is nearest 700 by CSS's rules, so it is the same face.
    check(ink(at(650)) == ink(bold));
};

// The codepoint convenience is the shaped path for one codepoint, so a walk
// by codepoint and a shaped run agree about a lone glyph.
auto tCodepointRasterizesThroughShaping =
    test("Shaping/oneCodepointRasterizesAsItsShapedGlyph") = []
{
    const auto rasterizer = GlyphRasterizer {requestFor(proportionalFamily())};

    if (!hasFamily(rasterizer, proportionalFamily()))
        return;

    const auto walked = rasterizer.rasterize(U'A', FontStyle::Regular);
    const auto shaped = rasterizer.shape("A", {});

    check(walked.valid && !walked.isEmpty());
    check(shaped.glyphs.size() == 1);
    check(Maths::nearlyEqual(walked.advance, shaped.advance, 0.01f));
};

// The renderer measures what the shaper places, so a kerned pair is narrower
// than the sum of its parts there too - which is what layout sees.
auto tRendererMeasuresKerning = test("Shaping/rendererMeasuresTheKernedPair") = []
{
    if (!hasFamily(GlyphRasterizer {requestFor(proportionalFamily())},
                   proportionalFamily()))
        return;

    auto renderer = TextRenderer {32.f, proportionalFamily()};
    renderer.setViewport({320.f, 64.f}, 1.f);

    const auto font = Font {proportionalFamily(), 32.f};
    const auto pair = renderer.measure("AV", font);
    const auto parts = renderer.measure("A", font) + renderer.measure("V", font);

    check(pair > 0.f);
    check(pair < parts - 0.1f);

    // A weight asked for by number is a face of its own.
    auto light = font;
    light.weight = 300;
    check(renderer.measure("AV", light) > 0.f);
};

// A family's heaviest faces are often its condensed ones (Helvetica Neue
// ships Condensed Black and nothing wider above Bold). CSS matches by
// stretch before weight, so a 900 in such a family is its bold, not a
// narrow face: the glyph is as wide as the bold's, not narrower.
auto tWidthBeforeWeight =
    test("Shaping/normalWidthIsPreferredToAHeavierCondensedFace") = []
{
    const auto rasterizer = GlyphRasterizer {requestFor(weightedFamily())};

    if (!hasFamily(rasterizer, weightedFamily()))
        return;

    const auto bold = rasterizer.shape("M", {700, false});
    const auto black = rasterizer.shape("M", {900, false});

    check(bold.glyphs.size() == 1 && black.glyphs.size() == 1);
    check(black.advance >= bold.advance - 0.01f);
};

// The scale is how finely a glyph is rasterized and nothing else: the same
// string at the same point size measures the same on a Retina panel and off
// one. An optically sized face is where that used to go wrong -- the platform
// picks the axis off the font's own size, which is the point size times the
// scale, so the face was shaped in its display design at 2x and its text
// design at 1x, and a document measured at one scale and drawn at the other
// was a tenth too wide.
auto tOpticalSizeFollowsThePointSize =
    test("Shaping/anOpticallySizedFaceMeasuresTheSameAtEveryScale") = []
{
    const auto* family = opticallySizedFamily();

    if (!hasFamily(GlyphRasterizer {requestFor(family, 16.f)}, family))
        return;

    const auto measured = [family](float scale)
    {
        auto request = requestFor(family, 16.f);
        request.scale = scale;

        const auto rasterizer = GlyphRasterizer {request};

        return rasterizer.shape("block or inline", {}).advance / scale;
    };

    const auto atOne = measured(1.f);
    const auto atTwo = measured(2.f);

    check(atOne > 0.f);
    check(Maths::nearlyEqual(atTwo, atOne, 0.01f));
};

// PingFang has tracking but no optical-size axis; its Han glyphs are an em wide.
auto tNoOpticalSizeAxisKeepsTheTracking =
    test("Shaping/aFaceWithNoOpticalSizeAxisKeepsItsOwnTracking") = []
{
    constexpr auto family = "PingFang SC";

    if (!hasFamily(GlyphRasterizer {requestFor(family)}, family))
        return;

    for (const auto pointSize: {13.f, 16.f, 32.f})
        for (const auto scale: {1.f, 2.f})
        {
            auto request = requestFor(family, pointSize);
            request.scale = scale;

            const auto rasterizer = GlyphRasterizer {request};
            const auto text = utf8Of({0x4E2D, 0x6587});
            const auto advance = rasterizer.shape(text, {}).advance / scale;

            check(Maths::nearlyEqual(advance, 2.f * pointSize, 0.01f));
        }
};
