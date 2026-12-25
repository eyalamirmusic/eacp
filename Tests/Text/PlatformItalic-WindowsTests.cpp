#include "Common.h"

#include <cmath>

// DirectWrite's own italics, in faces that Windows installs.

using namespace nano;
using namespace eacp;
using namespace eacp::Text;

namespace PlatformItalicWindowsTests
{
namespace
{
constexpr const char* variableFamilies[] = {"Bahnschrift", "Segoe UI Variable Text"};
constexpr const char* familiesWithItalicFaces[] = {"Arial", "Segoe UI"};
constexpr int weights[] = {400, 500, 700, 900};

GlyphRasterizer rasterizerFor(const char* family)
{
    return GlyphRasterizer {{.family = family,
                             .pointSize = 96.f,
                             .scale = 1.f,
                             .engine = GlyphEngine::Platform}};
}

GlyphBitmap drawnStem(const GlyphRasterizer& rasterizer, const FontVariant& variant)
{
    const auto run = rasterizer.shape("I", variant);

    return run.glyphs.empty() ? GlyphBitmap {}
                              : rasterizer.rasterize(run.glyphs[0].key, variant, {});
}

double inkOf(const GlyphBitmap& bitmap)
{
    auto total = 0.0;

    for (const auto coverage: bitmap.pixels)
        total += coverage / 255.0;

    return total;
}

int leftEdgeOf(const GlyphBitmap& bitmap, int row)
{
    for (auto column = 0; column < bitmap.width; ++column)
        if (bitmap.pixels[row * bitmap.bytesPerRow() + column] > 127)
            return column;

    return -1;
}

double leanInDegrees(const GlyphBitmap& bitmap)
{
    const auto top = bitmap.height / 5;
    const auto bottom = bitmap.height - 1 - top;

    if (bottom <= top)
        return 0.0;

    const auto shift = leftEdgeOf(bitmap, top) - leftEdgeOf(bitmap, bottom);

    return std::atan2((double) shift, (double) (bottom - top)) * 180.0 / Maths::pi;
}

void checkBoldItalicIsHeavier(const char* family)
{
    const auto rasterizer = rasterizerFor(family);

    if (!hasFamily(rasterizer, family))
        return;

    const auto regular = inkOf(drawnStem(rasterizer, {400, true}));
    const auto bold = inkOf(drawnStem(rasterizer, {700, true}));

    check(regular > 0.0 && bold > regular * 1.2,
          Strings::format(
              "{}: ink {} regular italic, {} bold italic", family, regular, bold));
}
} // namespace

auto tVariableFontsLean =
    test("PlatformItalicWindows/aVariableFontWithNoItalicLeansAtEveryWeight") = []
{
    for (const auto* family: variableFamilies)
    {
        const auto rasterizer = rasterizerFor(family);

        if (!hasFamily(rasterizer, family))
            continue;

        for (const auto weight: weights)
        {
            const auto upright = leanInDegrees(drawnStem(rasterizer, {weight}));
            const auto italic = leanInDegrees(drawnStem(rasterizer, {weight, true}));

            check(std::abs(upright) < 1.0);
            check(italic > 15.0 && italic < 25.0,
                  Strings::format(
                      "{} at {} leans {} degrees", family, weight, italic));
        }
    }
};

auto tWithheldItalicsStand =
    test("PlatformItalicWindows/aVariableFontsWithheldItalicStaysUpright") = []
{
    for (const auto* family: variableFamilies)
    {
        const auto rasterizer = rasterizerFor(family);

        if (!hasFamily(rasterizer, family))
            continue;

        for (const auto weight: weights)
        {
            const auto withheld = drawnStem(rasterizer, {weight, true, false});

            check(!withheld.isEmpty() && std::abs(leanInDegrees(withheld)) < 1.0);
        }
    }
};

auto tVariableBoldItalicIsHeavier =
    test("PlatformItalicWindows/aVariableFontsBoldItalicIsNotItsRegularItalic") = []
{
    for (const auto* family: variableFamilies)
        checkBoldItalicIsHeavier(family);
};

auto tBoldItalicFaceIsHeavier =
    test("PlatformItalicWindows/aBoldItalicFaceIsNotTheRegularItalicOne") = []
{
    for (const auto* family: familiesWithItalicFaces)
        checkBoldItalicIsHeavier(family);
};

auto tLeaningMovesNoAdvance =
    test("PlatformItalicWindows/leaningAVariableFontMovesNoAdvance") = []
{
    for (const auto* family: variableFamilies)
    {
        const auto rasterizer = rasterizerFor(family);

        if (!hasFamily(rasterizer, family))
            continue;

        for (const auto weight: weights)
        {
            const auto upright = rasterizer.shape("Hamburg fonts", {weight});
            const auto italic = rasterizer.shape("Hamburg fonts", {weight, true});

            check(Maths::nearlyEqual(italic.advance, upright.advance, 0.01f),
                  Strings::format("{} at {}: {} upright, {} italic",
                                  family,
                                  weight,
                                  upright.advance,
                                  italic.advance));
        }
    }
};

auto tFallbacksStaySeparate =
    test("PlatformItalicWindows/aFallbackInAnItalicKeepsItsOwnFace") = []
{
    for (const auto* family: variableFamilies)
    {
        const auto rasterizer = rasterizerFor(family);

        if (!hasFamily(rasterizer, family))
            continue;

        const auto run = rasterizer.shape(utf8Of({U'I', 0x65E5}), {400, true});

        check(run.glyphs.size() == 2);

        if (run.glyphs.size() == 2)
            check(run.glyphs[0].key.font == 0 && run.glyphs[1].key.font != 0);
    }
};
} // namespace PlatformItalicWindowsTests
