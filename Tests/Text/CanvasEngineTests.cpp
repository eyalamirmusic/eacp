#include "Common.h"

#include <ResEmbed/ResEmbed.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <string>

// The canvas engine drawing DejaVu Sans, embedded from ThirdParty/DejaVu, so
// that every platform draws the same outlines.

using namespace nano;
using namespace eacp;
using namespace eacp::Text;

namespace CanvasEngineTests
{
namespace
{
constexpr auto regular = FontVariant {400};
constexpr auto bold = FontVariant {700};
constexpr auto italic = FontVariant {400, true};
constexpr auto boldItalic = FontVariant {700, true};

constexpr auto tallSize = 96.f;

// In ems, of DejaVu Sans.
constexpr auto heightOfL = 1556.0 / 2048.0;

constexpr auto tones =
    std::array {TextTone::Dark, TextTone::Middle, TextTone::Light};

constexpr auto characters = "agjQWX@#|_,'\"~fy019%";

void replaceInPlace(std::string& bytes, std::string_view from, std::string_view to)
{
    for (auto at = bytes.find(from); at != std::string::npos;
         at = bytes.find(from, at + to.size()))
        bytes.replace(at, from.size(), to);
}

std::string asUtf16BigEndian(std::string_view ascii)
{
    auto wide = std::string {};

    for (const auto character: ascii)
    {
        wide += '\0';
        wide += character;
    }

    return wide;
}

// Renamed, so that other tests asking for DejaVu Sans find the installed one.
std::string embeddedFamily()
{
    static const auto family = []
    {
        constexpr auto name = std::string_view {"DejaVu"};
        constexpr auto uniqueName = std::string_view {"EacpVu"};

        auto font = ResEmbed::get("DejaVuSans.ttf", "TextTestFonts").toString();
        replaceInPlace(font, name, uniqueName);
        replaceInPlace(font, asUtf16BigEndian(name), asUtf16BigEndian(uniqueName));

        const auto registered = registerMemoryFont(font.data(), (int) font.size());

        return registered ? registered->family : std::string {};
    }();

    return family;
}

GlyphRasterizer rasterizerFor(GlyphEngine engine, float pixelSize)
{
    return GlyphRasterizer {{.family = embeddedFamily(),
                             .pointSize = pixelSize,
                             .scale = 1.f,
                             .engine = engine}};
}

bool canDrawEmbeddedFont()
{
    if (!supportsGlyphEngine(GlyphEngine::Canvas))
        return false;

    const auto registered = embeddedFamily() == "EacpVu Sans";
    check(registered);

    return registered;
}

GlyphBitmap drawn(const GlyphRasterizer& rasterizer,
                  const char* character,
                  const FontVariant& variant = regular,
                  const RasterRequest& request = {})
{
    const auto run = rasterizer.shape(character, variant);

    return run.glyphs.empty()
               ? GlyphBitmap {}
               : rasterizer.rasterize(run.glyphs[0].key, variant, request);
}

struct RowInk
{
    double centre() const { return moment / total; }

    double total = 0.0;
    double moment = 0.0;
};

RowInk inkInRows(const GlyphBitmap& bitmap, int first, int last)
{
    auto ink = RowInk {};

    for (auto y = first; y < last; ++y)
        for (auto x = 0; x < bitmap.width; ++x)
        {
            const auto coverage = (double) bitmap.pixels[y * bitmap.width + x];

            ink.total += coverage;
            ink.moment += coverage * (bitmap.bearingX + x + 0.5);
        }

    return ink;
}

RowInk inkOf(const GlyphBitmap& bitmap)
{
    return inkInRows(bitmap, 0, bitmap.height);
}

double leanOf(const GlyphRasterizer& rasterizer, const FontVariant& variant)
{
    const auto bitmap = drawn(rasterizer, "l", variant);
    const auto middle = bitmap.height / 2;

    return inkInRows(bitmap, 0, middle).centre()
           - inkInRows(bitmap, middle, bitmap.height).centre();
}

double inkGainedByBold(const GlyphRasterizer& rasterizer)
{
    return inkOf(drawn(rasterizer, "l", bold)).total
           - inkOf(drawn(rasterizer, "l")).total;
}

template <std::size_t Size>
bool hasPixelsWithin(const GlyphBitmap& bitmap,
                     const std::array<int, Size>& expected,
                     int tolerance)
{
    const auto isNear = [&](int a, int b) { return std::abs(a - b) <= tolerance; };

    return std::equal(expected.begin(),
                      expected.end(),
                      bitmap.pixels.begin(),
                      bitmap.pixels.end(),
                      isNear);
}

bool hasEmptyBorder(const GlyphBitmap& bitmap)
{
    for (auto y = 0; y < bitmap.height; ++y)
        for (auto x = 0; x < bitmap.width; ++x)
        {
            const auto isBorder =
                x == 0 || y == 0 || x == bitmap.width - 1 || y == bitmap.height - 1;

            if (isBorder && bitmap.pixels[y * bitmap.width + x] != 0)
                return false;
        }

    return true;
}

bool fitsAndIsInked(const GlyphRasterizer& rasterizer,
                    const ShapedGlyph& glyph,
                    const FontVariant& variant)
{
    const auto phases = rasterizer.subpixelGrid().phases;

    for (const auto tone: tones)
        for (auto phase = 0; phase < phases; ++phase)
        {
            const auto request =
                RasterRequest {(float) phase / (float) phases, tone};
            const auto bitmap = rasterizer.rasterize(glyph.key, variant, request);

            if (!bitmap.valid || bitmap.isEmpty() || !hasEmptyBorder(bitmap)
                || inkOf(bitmap).total <= 0.0)
                return false;
        }

    return true;
}
} // namespace

auto tNothingIsClipped = test("CanvasEngine/noInkReachesTheEdgeOfAMask") = []
{
    // CoreText sizes the masks on Apple.
    if (!canDrawEmbeddedFont() || Platform::isApple())
        return;

    for (const auto size:
         {7.f, 8.f, 11.f, 12.f, 13.f, 13.5f, 16.f, 18.f, 26.f, 48.f})
    {
        const auto canvas = rasterizerFor(GlyphEngine::Canvas, size);

        for (const auto& variant: {regular, bold, italic, boldItalic})
        {
            const auto run = canvas.shape(characters, variant);

            for (const auto& glyph: run.glyphs)
                check(fitsAndIsInked(canvas, glyph, variant),
                      Strings::format("glyph {} at {} pixels, weight {}, italic {}",
                                      glyph.key.glyph,
                                      size,
                                      variant.weight,
                                      variant.italic));
        }
    }
};

auto tSameOnEveryPlatform = test("CanvasEngine/aMaskIsTheSameOnEveryPlatform") = []
{
    // CoreText sizes the masks on Apple.
    if (!canDrawEmbeddedFont() || Platform::isApple())
        return;

    constexpr auto width = 7;
    constexpr auto height = 9;
    // clang-format off
    constexpr auto expected = std::array<int, width * height> {
        0,  0,   0,   0,   0,   0, 0,
        0,  0,  69, 175, 238, 192, 0,
        0, 10, 240,  81,   3,  50, 0,
        0, 84, 192,   0,   0,   0, 0,
        0, 99, 178,   0,   0,   0, 0,
        0, 20, 240,  33,   0,  12, 0,
        0,  0, 109, 218, 205, 213, 0,
        0,  0,   0,   1,  28,   3, 0,
        0,  0,   0,   0,   0,   0, 0};
    // clang-format on

    const auto found = drawn(rasterizerFor(GlyphEngine::Canvas, 10.f), "c");

    check(found.width == width && found.bearingX == -1.f && found.bearingY == 7.f);
    check(hasPixelsWithin(found, expected, 1));
};

auto tSameStylesOnEveryPlatform =
    test("CanvasEngine/aSyntheticBoldItalicIsTheSameOnEveryPlatform") = []
{
    // Apple makes no bold of its own.
    if (!canDrawEmbeddedFont() || Platform::isApple())
        return;

    constexpr auto width = 8;
    constexpr auto height = 9;
    // clang-format off
    constexpr auto expected = std::array<int, width * height> {
        0,   0,   0,   0,   0,   0,  0, 0,
        0,   0,   6,  76, 159, 163, 50, 0,
        0,   2, 202, 171,  68,  91, 42, 0,
        0, 107, 214,   3,   0,   0,  0, 0,
        0, 217, 120,   0,   0,   0,  0, 0,
        0, 224, 149,   0,   1,  11,  0, 0,
        0,  81, 211, 217, 219,  62,  0, 0,
        0,   0,   0,  27,   5,   0,  0, 0,
        0,   0,   0,   0,   0,   0,  0, 0};
    // clang-format on

    const auto found =
        drawn(rasterizerFor(GlyphEngine::Canvas, 10.f), "c", boldItalic);

    check(found.width == width && found.bearingX == 0.f && found.bearingY == 7.f);
    check(hasPixelsWithin(found, expected, 2));
};

auto tDiffersFromPlatform =
    test("CanvasEngine/masksDifferFromThePlatformsAndAdvancesDoNot") = []
{
    if (!canDrawEmbeddedFont())
        return;

    const auto canvas = drawn(rasterizerFor(GlyphEngine::Canvas, 26.f), "g");
    const auto platform = drawn(rasterizerFor(GlyphEngine::Platform, 26.f), "g");

    check(canvas.format == GlyphFormat::Mask);
    check(!canvas.isEmpty() && !platform.isEmpty());
    check(canvas.pixels != platform.pixels);
    check(canvas.advance == platform.advance);
};

auto tBoldIsHeavier = test("CanvasEngine/aBoldTheFamilyLacksIsMadeHeavier") = []
{
    if (!canDrawEmbeddedFont() || Platform::isApple())
        return;

    const auto canvas = rasterizerFor(GlyphEngine::Canvas, 26.f);
    const auto upright = inkOf(drawn(canvas, "l")).total;
    const auto heavy = inkOf(drawn(canvas, "l", bold)).total;

    check(heavy > upright * 1.1);
};

auto tItalicLeans = test("CanvasEngine/anItalicTheFamilyLacksLeans") = []
{
    if (!canDrawEmbeddedFont())
        return;

    const auto canvas = rasterizerFor(GlyphEngine::Canvas, 48.f);

    check(Maths::nearlyEqual(leanOf(canvas, regular), 0.0, 0.1));
    check(leanOf(canvas, italic) > 3.0);
};

auto tItalicLeansByTheSharedAngle =
    test("CanvasEngine/aSyntheticItalicLeansByTheSameAngleEverywhere") = []
{
    if (!canDrawEmbeddedFont())
        return;

    const auto canvas = rasterizerFor(GlyphEngine::Canvas, tallSize);
    const auto shear = std::tan(syntheticItalicAngle * std::numbers::pi / 180.0);
    const auto expected = shear * tallSize * heightOfL / 2.0;

    for (const auto& variant: {italic, boldItalic})
        check(
            Maths::nearlyEqual(leanOf(canvas, variant), expected, expected * 0.06));
};

auto tBoldOnlyWidens =
    test("CanvasEngine/aSyntheticBoldWidensStemsAndRaisesNothing") = []
{
    // Apple makes no bold of its own.
    if (!canDrawEmbeddedFont() || Platform::isApple())
        return;

    constexpr auto stemWidening = 0.02;

    const auto canvas = rasterizerFor(GlyphEngine::Canvas, tallSize);
    const auto expected = tallSize * stemWidening * tallSize * heightOfL * 255.0;

    check(Maths::nearlyEqual(inkGainedByBold(canvas), expected, expected * 0.05));

    for (const auto* character: {"l", "o", "H"})
    {
        const auto plain = drawn(canvas, character);
        const auto heavy = drawn(canvas, character, bold);

        check(heavy.bearingY == plain.bearingY && heavy.height == plain.height,
              character);
        check(heavy.bearingX == plain.bearingX, character);
    }
};

auto tStylesMoveNoAdvance =
    test("CanvasEngine/syntheticStylesAdvanceAsThePlatforms") = []
{
    if (!canDrawEmbeddedFont())
        return;

    const auto canvas = rasterizerFor(GlyphEngine::Canvas, 26.f);
    const auto platform = rasterizerFor(GlyphEngine::Platform, 26.f);

    for (const auto& variant: {italic, bold, boldItalic})
    {
        check(drawn(canvas, "g", variant).advance
              == drawn(platform, "g", variant).advance);
        check(canvas.shape(characters, variant).advance
              == platform.shape(characters, variant).advance);
    }
};

auto tSubpixelPositions = test("CanvasEngine/aPhaseMovesTheInkByItsFraction") = []
{
    if (!canDrawEmbeddedFont())
        return;

    const auto canvas = rasterizerFor(GlyphEngine::Canvas, 26.f);
    const auto grid = canvas.subpixelGrid();

    check(grid.phases == 2 && grid.floors);

    const auto whole = inkOf(drawn(canvas, "n"));
    const auto half = inkOf(drawn(canvas, "n", regular, {0.5f}));

    check(Maths::nearlyEqual(half.centre() - whole.centre(), 0.5, 0.02));
    check(Maths::nearlyEqual(half.total, whole.total, whole.total * 0.01));
};

auto tLightTextIsThickened = test("CanvasEngine/lighterTextIsThicker") = []
{
    if (!canDrawEmbeddedFont())
        return;

    const auto canvas = rasterizerFor(GlyphEngine::Canvas, 26.f);

    const auto inkAt = [&](TextTone tone)
    { return inkOf(drawn(canvas, "n", regular, {0.f, tone})).total; };

    check(inkAt(TextTone::Middle) > inkAt(TextTone::Dark));
    check(inkAt(TextTone::Light) > inkAt(TextTone::Middle));
};

auto tSmallTextIsFitted = test("CanvasEngine/smallTextIsFittedToTheRows") = []
{
    if (!canDrawEmbeddedFont())
        return;

    const auto topRowOf = [](const FontVariant& variant)
    {
        const auto bitmap =
            drawn(rasterizerFor(GlyphEngine::Canvas, 12.f), "z", variant);

        for (auto y = 0; y < bitmap.height; ++y)
        {
            const auto* row = bitmap.pixels.data() + y * bitmap.width;
            const auto strongest = (int) *std::max_element(row, row + bitmap.width);

            if (strongest > 0)
                return strongest;
        }

        return 0;
    };

    const auto fitted = topRowOf(regular);
    const auto unfitted = topRowOf(italic);

    check(fitted > unfitted + 30,
          Strings::format("fitted {}, unfitted {}", fitted, unfitted));
};

auto tColourGlyphsStayThePlatforms =
    test("CanvasEngine/colourGlyphsStayThePlatforms") = []
{
    if (!canDrawEmbeddedFont())
        return;

    const auto text = utf8Of({grinningFace});
    const auto platform =
        drawn(rasterizerFor(GlyphEngine::Platform, 26.f), text.c_str());
    const auto canvas =
        drawn(rasterizerFor(GlyphEngine::Canvas, 26.f), text.c_str());

    if (platform.format != GlyphFormat::Color)
        return;

    check(canvas.format == GlyphFormat::Color);
    check(canvas.pixels == platform.pixels);
};

auto tSpacesStayEmpty = test("CanvasEngine/aSpaceIsValidAndEmpty") = []
{
    if (!canDrawEmbeddedFont())
        return;

    const auto space = drawn(rasterizerFor(GlyphEngine::Canvas, 26.f), " ");

    check(space.valid);
    check(space.isEmpty());
    check(space.advance > 0.f);
};

auto tUndrawableSizes = test("CanvasEngine/aSizeNoMaskCanHoldDrawsNothing") = []
{
    if (!canDrawEmbeddedFont())
        return;

    constexpr auto infinity = std::numeric_limits<float>::infinity();
    constexpr auto notANumber = std::numeric_limits<float>::quiet_NaN();

    for (const auto size: {0.f,
                           -12.f,
                           notANumber,
                           infinity,
                           16385.f,
                           1e6f,
                           1e9f,
                           1e18f,
                           std::numeric_limits<float>::max()})
    {
        const auto canvas = rasterizerFor(GlyphEngine::Canvas, size);

        for (const auto& variant: {regular, boldItalic})
        {
            const auto bitmap = drawn(canvas, "@", variant);
            const auto what =
                Strings::format("{} pixels, weight {}", size, variant.weight);

            check(bitmap.valid && bitmap.isEmpty(), what);
            check(bitmap.pixels.empty(), what);
            check(std::isfinite(bitmap.advance) && bitmap.advance >= 0.f, what);
        }
    }

    const auto scaled = GlyphRasterizer {{.family = embeddedFamily(),
                                          .pointSize = 12.f,
                                          .scale = 1e30f,
                                          .engine = GlyphEngine::Canvas}};

    check(drawn(scaled, "@").isEmpty(), "a scale of 1e30");
};

auto tHugeAdvances = test("CanvasEngine/aHugeAdvanceStaysThatOfALargeSize") = []
{
    // FreeType and HarfBuzz hold a size in fixed point.
    if (!canDrawEmbeddedFont() || !(Platform::isLinuxFamily() || Platform::isWeb()))
        return;

    const auto advanceAt = [](float size)
    { return drawn(rasterizerFor(GlyphEngine::Canvas, size), "@").advance; };

    constexpr auto largestSize = Platform::isWeb() ? 16384.f : 1048576.f;
    const auto pastLargestSize = largestSize + 1.f;
    const auto largest = advanceAt(pastLargestSize);

    check(largest > largestSize * 0.9f && largest < largestSize * 1.1f);

    for (const auto size: {1e9f, 1e18f, std::numeric_limits<float>::max()})
    {
        const auto what = Strings::format("{} pixels", size);

        check(advanceAt(size) == largest, what);
        check(drawn(rasterizerFor(GlyphEngine::Platform, size), "@").isEmpty(),
              what);
    }
};

} // namespace CanvasEngineTests
