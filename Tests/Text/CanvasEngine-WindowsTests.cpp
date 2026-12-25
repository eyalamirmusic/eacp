#include "Common.h"

// The canvas engine drawing DirectWrite faces that Windows installs.

using namespace nano;
using namespace eacp;
using namespace eacp::Text;

namespace CanvasEngineWindowsTests
{
namespace
{
constexpr auto regular = FontVariant {400};
constexpr auto bold = FontVariant {700};

GlyphRasterizer
    rasterizerFor(const char* family, GlyphEngine engine, float pixelSize)
{
    return GlyphRasterizer {
        {.family = family, .pointSize = pixelSize, .scale = 1.f, .engine = engine}};
}

GlyphBitmap drawn(const GlyphRasterizer& rasterizer,
                  const char* character,
                  const FontVariant& variant = regular)
{
    const auto run = rasterizer.shape(character, variant);

    return run.glyphs.empty() ? GlyphBitmap {}
                              : rasterizer.rasterize(run.glyphs[0].key, variant, {});
}

double inkOf(const GlyphBitmap& bitmap)
{
    auto total = 0.0;

    for (const auto coverage: bitmap.pixels)
        total += coverage;

    return total;
}

double inkGainedByBold(const GlyphRasterizer& rasterizer)
{
    return inkOf(drawn(rasterizer, "l", bold)) - inkOf(drawn(rasterizer, "l"));
}
} // namespace

auto tColourFontsStayThePlatforms =
    test("CanvasEngineWindows/aColourFontsPlainGlyphsStayThePlatforms") = []
{
    constexpr auto family = "Segoe UI Emoji";
    const auto platform = rasterizerFor(family, GlyphEngine::Platform, 26.f);
    const auto canvas = rasterizerFor(family, GlyphEngine::Canvas, 26.f);

    if (!resolvesFamily(canvas, family, "platform's drawing of colour fonts"))
        return;

    const auto expected = drawn(platform, "5");
    const auto found = drawn(canvas, "5");

    check(expected.format == GlyphFormat::Mask && !expected.isEmpty());
    check(found.pixels == expected.pixels);
};

auto tVariableFontsFollowTheirAxes =
    test("CanvasEngineWindows/aVariableFontIsDrawnAtItsWeight") = []
{
    constexpr auto family = "Bahnschrift";
    const auto platform = rasterizerFor(family, GlyphEngine::Platform, 96.f);
    const auto canvas = rasterizerFor(family, GlyphEngine::Canvas, 96.f);

    if (!hasFamily(canvas, family))
        return;

    const auto expected = inkGainedByBold(platform);

    check(expected > 0.0);
    check(Maths::nearlyEqual(inkGainedByBold(canvas), expected, expected * 0.1));
};

auto tVariableFontsLeanAtTheirWeight =
    test("CanvasEngineWindows/aVariableFontKeepsItsWeightWhenItLeans") = []
{
    constexpr auto family = "Bahnschrift";
    const auto canvas = rasterizerFor(family, GlyphEngine::Canvas, 96.f);

    if (!hasFamily(canvas, family))
        return;

    const auto requestedFace =
        GlyphKey {canvas.shape("I", bold).glyphs[0].key.glyph, 0};
    const auto upright = canvas.rasterize(requestedFace, bold, {});
    const auto leaning =
        canvas.rasterize(requestedFace, FontVariant {700, true}, {});

    check(leaning.width > upright.width + 10);
    check(Maths::nearlyEqual(inkOf(leaning), inkOf(upright), inkOf(upright) * 0.02));
};

auto tOpticalSizeOfAnInstalledFont =
    test("CanvasEngineWindows/anInstalledFontTakesThePointSizeOnItsOpticalAxis") = []
{
    constexpr auto family = "Segoe UI Variable Text";
    const auto small = rasterizerFor(family, GlyphEngine::Canvas, 8.f);
    const auto large = rasterizerFor(family, GlyphEngine::Canvas, 36.f);

    if (!hasFamily(small, family))
        return;

    for (const auto& variant:
         {regular, bold, FontVariant {400, true}, FontVariant {700, true}})
    {
        const auto advanceInEms = [&](const GlyphRasterizer& rasterizer)
        {
            const auto run = rasterizer.shape("n", variant);
            const auto bitmap = rasterizer.rasterize(run.glyphs[0].key, variant, {});

            check(Maths::nearlyEqual(run.advance, bitmap.advance, 0.01f));

            return run.advance / rasterizer.request().pixelSize();
        };

        check(advanceInEms(small) > advanceInEms(large) + 0.005f);
    }

    const auto emoji = utf8Of({U'n', grinningFace});
    const auto mixed = small.shape(emoji, regular);

    check(mixed.glyphs.size() == 2 && mixed.glyphs[0].key.font == 0
          && mixed.glyphs[1].key.font != 0);
};

auto tInstalledFontsAreSmoothed =
    test("CanvasEngineWindows/installedFontsDifferFromThePlatform") = []
{
    constexpr auto family = "Arial";
    const auto platform = rasterizerFor(family, GlyphEngine::Platform, 13.f);
    const auto canvas = rasterizerFor(family, GlyphEngine::Canvas, 13.f);

    if (!resolvesFamily(canvas, family, "canvas engine on an installed font"))
        return;

    check(!drawn(canvas, "g").isEmpty());
    check(drawn(canvas, "g").pixels != drawn(platform, "g").pixels);
    check(drawn(canvas, "g").advance == drawn(platform, "g").advance);
};
} // namespace CanvasEngineWindowsTests
