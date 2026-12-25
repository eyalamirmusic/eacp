#include "Common.h"

#include <eacp/Core/Apple/CFRef.h>
#include <eacp/Text/CanvasGlyphs-Apple.h>

#include <CoreText/CoreText.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>

// Glyph masks by eacp-canvas against the ones CoreText draws.

using namespace nano;
using namespace eacp;
using namespace eacp::Text;

namespace CanvasGlyphTests
{
constexpr auto characters =
    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,;:!?@#";

constexpr auto systemFamily = ".AppleSystemUIFont";
constexpr auto systemMonoFace = ".AppleSystemUIFontMonospaced-Regular";
constexpr auto systemMonoFamily = ".AppleSystemUIFontMonospaced";

constexpr auto tones =
    std::array {TextTone::Dark, TextTone::Middle, TextTone::Light};

// Out of 255.
constexpr auto farOff = 8;
constexpr auto smoothedCurveNotch = 47;

struct MaskDifference
{
    int worst = 0;
    int farPixels = 0;
    int misplaced = 0;
};

bool samePlacement(const GlyphBitmap& a, const GlyphBitmap& b)
{
    return a.valid == b.valid && a.format == b.format && a.width == b.width
           && a.height == b.height && a.bearingX == b.bearingX
           && a.bearingY == b.bearingY && a.advance == b.advance
           && a.pixels.size() == b.pixels.size();
}

void addDifference(MaskDifference& total, const GlyphBitmap& a, const GlyphBitmap& b)
{
    if (!samePlacement(a, b))
    {
        ++total.misplaced;
        return;
    }

    for (auto index = 0; index < a.pixels.size(); ++index)
    {
        const auto off = std::abs((int) a.pixels[index] - (int) b.pixels[index]);

        total.worst = std::max(total.worst, off);
        total.farPixels += off > farOff ? 1 : 0;
    }
}

struct EnginePair
{
    explicit EnginePair(const char* family, float pointSize, float scale)
        : platform({family, pointSize, scale})
        , canvas({family, pointSize, scale, GlyphEngine::Canvas})
    {
    }

    MaskDifference difference(const FontVariant& variant, TextTone tone) const
    {
        auto total = MaskDifference {};
        const auto run = platform.shape(characters, variant);
        const auto phases = platform.subpixelGrid().phases;

        for (const auto& placed: run.glyphs)
            for (auto phase = 0; phase < phases; ++phase)
            {
                const auto request =
                    RasterRequest {(float) phase / (float) phases, tone};

                addDifference(total,
                              platform.rasterize(placed.key, variant, request),
                              canvas.rasterize(placed.key, variant, request));
            }

        return total;
    }

    GlyphRasterizer platform;
    GlyphRasterizer canvas;
};

// The most a tone may differ by: its worst pixel, and how many are farOff.
struct ToneBound
{
    int worst = 0;
    int farPixels = 0;
};

struct MeasuredFont
{
    const char* name;
    const char* resolved;
    int weight;
    float pointSize;
    float scale;
    std::array<ToneBound, 3> bounds;
};

void checkMeasured(const MeasuredFont& measured)
{
    const auto engines =
        EnginePair {measured.name, measured.pointSize, measured.scale};

    if (!resolvesFamily(engines.platform, measured.resolved, "canvas engine"))
        return;

    for (auto index = 0; index < (int) tones.size(); ++index)
    {
        const auto tone = tones[(std::size_t) index];
        const auto bound = measured.bounds[(std::size_t) index];
        const auto found = engines.difference({measured.weight}, tone);

        check(found.misplaced == 0 && found.worst <= bound.worst
                  && found.farPixels <= bound.farPixels,
              Strings::format("{} {} at {} points on {}x, tone {}: worst {}, {} "
                              "pixels far off, {} misplaced",
                              measured.name,
                              measured.weight,
                              measured.pointSize,
                              measured.scale,
                              index,
                              found.worst,
                              found.farPixels,
                              found.misplaced));
    }
}

auto tUnfittedMasksMatch =
    test("CanvasGlyphs/unfittedMasksAreCoreTextsButForSmoothedCurveNotches") = []
{
    constexpr auto measured = std::array {
        MeasuredFont {systemFamily,
                      systemFamily,
                      400,
                      13.f,
                      2.f,
                      {{{9, 1}, {20, 71}, {33, 104}}}},
        MeasuredFont {systemFamily,
                      systemFamily,
                      400,
                      48.f,
                      2.f,
                      {{{23, 35}, {23, 35}, {23, 35}}}},
        MeasuredFont {systemFamily,
                      systemFamily,
                      700,
                      13.f,
                      2.f,
                      {{{12, 4}, {24, 68}, {46, 96}}}},
        MeasuredFont {systemFamily,
                      systemFamily,
                      700,
                      48.f,
                      2.f,
                      {{{35, 41}, {35, 41}, {35, 41}}}},
        MeasuredFont {systemMonoFace,
                      systemMonoFamily,
                      400,
                      13.f,
                      2.f,
                      {{{12, 7}, {24, 46}, {46, 84}}}},
        MeasuredFont {systemMonoFace,
                      systemMonoFamily,
                      400,
                      48.f,
                      2.f,
                      {{{23, 31}, {23, 31}, {23, 31}}}},
        MeasuredFont {"Helvetica Neue",
                      "Helvetica Neue",
                      400,
                      13.f,
                      2.f,
                      {{{44, 37}, {40, 162}, {46, 548}}}},
        MeasuredFont {"Helvetica Neue",
                      "Helvetica Neue",
                      400,
                      48.f,
                      2.f,
                      {{{46, 292}, {46, 292}, {46, 292}}}},
        MeasuredFont {
            "Menlo", "Menlo", 400, 13.f, 2.f, {{{12, 8}, {24, 16}, {46, 38}}}},
        MeasuredFont {
            "Menlo", "Menlo", 400, 48.f, 2.f, {{{22, 14}, {22, 14}, {22, 14}}}},
        MeasuredFont {
            "Times", "Times", 400, 13.f, 2.f, {{{12, 26}, {24, 100}, {47, 137}}}},
        MeasuredFont {
            "Times", "Times", 400, 48.f, 2.f, {{{23, 40}, {23, 40}, {23, 40}}}}};

    for (const auto& font: measured)
        checkMeasured(font);
};

auto tFittedMasksStayWithinTheirKnownGap =
    test("CanvasGlyphs/fittedMasksStayWithinTheirMeasuredGap") = []
{
    constexpr auto measured = std::array {
        MeasuredFont {systemFamily,
                      systemFamily,
                      400,
                      11.f,
                      1.f,
                      {{{3, 0}, {5, 0}, {16, 13}}}},
        MeasuredFont {systemFamily,
                      systemFamily,
                      400,
                      13.f,
                      1.f,
                      {{{3, 0}, {38, 69}, {47, 207}}}},
        MeasuredFont {systemFamily,
                      systemFamily,
                      700,
                      11.f,
                      1.f,
                      {{{29, 76}, {33, 86}, {45, 155}}}},
        MeasuredFont {systemFamily,
                      systemFamily,
                      700,
                      13.f,
                      1.f,
                      {{{4, 0}, {6, 0}, {23, 104}}}},
        MeasuredFont {systemMonoFace,
                      systemMonoFamily,
                      400,
                      11.f,
                      1.f,
                      {{{35, 10}, {35, 23}, {43, 107}}}},
        MeasuredFont {systemMonoFace,
                      systemMonoFamily,
                      400,
                      13.f,
                      1.f,
                      {{{4, 0}, {6, 0}, {49, 96}}}},
        MeasuredFont {"Helvetica Neue",
                      "Helvetica Neue",
                      400,
                      11.f,
                      1.f,
                      {{{5, 0}, {7, 0}, {15, 104}}}},
        MeasuredFont {"Helvetica Neue",
                      "Helvetica Neue",
                      400,
                      13.f,
                      1.f,
                      {{{6, 0}, {6, 0}, {41, 212}}}},
        MeasuredFont {
            "Menlo", "Menlo", 400, 11.f, 1.f, {{{48, 64}, {48, 34}, {46, 126}}}},
        MeasuredFont {
            "Menlo", "Menlo", 400, 13.f, 1.f, {{{39, 18}, {40, 27}, {49, 101}}}},
        MeasuredFont {
            "Times", "Times", 400, 11.f, 1.f, {{{46, 27}, {50, 47}, {52, 110}}}},
        MeasuredFont {
            "Times", "Times", 400, 13.f, 1.f, {{{39, 5}, {39, 10}, {38, 149}}}}};

    for (const auto& font: measured)
        checkMeasured(font);
};

auto tSyntheticItalicsLeanAndStayUnfitted =
    test("CanvasGlyphs/aSyntheticItalicIsLeaningAndNeverFitted") = []
{
    for (const auto scale: {1.f, 2.f})
    {
        const auto engines = EnginePair {"Monaco", 13.f, scale};

        if (!resolvesFamily(engines.platform, "Monaco", "synthetic italic"))
            return;

        for (const auto tone: tones)
        {
            const auto found = engines.difference({400, true}, tone);

            check(found.misplaced == 0);
            check(found.worst <= smoothedCurveNotch);
        }
    }
};

auto tColourGlyphsStayCoreTexts =
    test("CanvasGlyphs/colourGlyphsAreTheSameInBothEngines") = []
{
    const auto engines = EnginePair {"Menlo", 13.f, 2.f};
    const auto text = utf8Of({grinningFace});
    const auto fromPlatform = engines.platform.shape(text, {});
    const auto fromCanvas = engines.canvas.shape(text, {});

    check(fromPlatform.glyphs.size() == 1 && fromCanvas.glyphs.size() == 1);

    if (fromPlatform.glyphs.size() != 1 || fromCanvas.glyphs.size() != 1)
        return;

    const auto expected =
        engines.platform.rasterize(fromPlatform.glyphs[0].key, {}, {});
    const auto drawn = engines.canvas.rasterize(fromCanvas.glyphs[0].key, {}, {});

    check(expected.format == GlyphFormat::Color);
    check(!expected.isEmpty());
    check(samePlacement(expected, drawn));
    check(expected.pixels == drawn.pixels);
};

auto tSpacesStayEmpty = test("CanvasGlyphs/aSpaceIsValidAndEmpty") = []
{
    const auto engines = EnginePair {"Menlo", 13.f, 2.f};
    const auto space = engines.canvas.rasterize(U' ', FontStyle::Regular);

    check(space.valid);
    check(space.isEmpty());
    check(
        samePlacement(space, engines.platform.rasterize(U' ', FontStyle::Regular)));
};

auto tUnindexableSizes = test("CanvasGlyphs/aSizeNoBitmapCanIndexDrawsNothing") = []
{
    using Limits = std::numeric_limits<float>;

    for (const auto engine: {GlyphEngine::Platform, GlyphEngine::Canvas})
        for (const auto* family: {"Menlo", "Apple Color Emoji"})
            for (const auto size: {1e6f,
                                   1e9f,
                                   1e18f,
                                   Limits::max(),
                                   Limits::infinity(),
                                   Limits::quiet_NaN()})
            {
                const auto rasterizer = GlyphRasterizer {{.family = family,
                                                          .pointSize = size,
                                                          .scale = 1.f,
                                                          .engine = engine}};
                const auto bitmap = rasterizer.rasterize(U'8', FontStyle::Regular);
                const auto what = Strings::format("{} at {} pixels", family, size);

                check(bitmap.valid && bitmap.isEmpty(), what);
                check(bitmap.pixels.empty(), what);
            }
};

auto tMissingOutlinesAreLeftToCoreText =
    test("CanvasGlyphs/aGlyphWithoutAnOutlineIsDeclinedUntouched") = []
{
    constexpr auto untouched = std::uint8_t {7};
    const UniChar space = ' ';

    CFRef<CTFontRef> font(CTFontCreateWithName(CFSTR("Menlo"), 26.0, nullptr));
    auto glyph = CGGlyph {};
    CTFontGetGlyphsForCharacters(font, &space, &glyph, 1);

    auto bitmap = GlyphBitmap {};
    bitmap.width = 8;
    bitmap.height = 8;
    bitmap.pixels.assign(64, untouched);

    auto glyphs = CanvasGlyphs {};

    check(!glyphs.draw(bitmap, font, glyph, {1.0, 1.0}, 0.0));

    for (const auto pixel: bitmap.pixels)
        check(pixel == untouched);
};
} // namespace CanvasGlyphTests
