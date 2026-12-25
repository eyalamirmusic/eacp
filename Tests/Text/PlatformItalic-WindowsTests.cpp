#include "ItalicLean-Windows.h"

// DirectWrite's own italics, in faces that Windows installs.

using namespace nano;
using namespace eacp;
using namespace eacp::Text;

namespace PlatformItalicWindowsTests
{
using namespace ItalicLeanWindows;

namespace
{
GlyphRasterizer rasterizerFor(const char* family)
{
    return GlyphRasterizer {{.family = family,
                             .pointSize = 96.f,
                             .scale = 1.f,
                             .engine = GlyphEngine::Platform}};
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
        checkWithheldItalicIsUpright(rasterizerFor(family), family);
};

auto tVariableBoldItalicIsHeavier =
    test("PlatformItalicWindows/aVariableFontsBoldItalicIsNotItsRegularItalic") = []
{
    for (const auto* family: variableFamilies)
        checkBoldItalicIsHeavier(rasterizerFor(family), family);
};

auto tBoldItalicFaceIsHeavier =
    test("PlatformItalicWindows/aBoldItalicFaceIsNotTheRegularItalicOne") = []
{
    for (const auto* family: familiesWithItalicFaces)
        checkBoldItalicIsHeavier(rasterizerFor(family), family);
};

auto tLeaningMovesNoAdvance =
    test("PlatformItalicWindows/leaningAVariableFontMovesNoAdvance") = []
{
    for (const auto* family: variableFamilies)
        checkLeaningMovesNoAdvance(rasterizerFor(family), family);
};

auto tFallbacksStaySeparate =
    test("PlatformItalicWindows/aFallbackInAnItalicKeepsItsOwnFace") = []
{
    for (const auto* family: variableFamilies)
        checkFallbackKeepsItsOwnFace(rasterizerFor(family), family);
};
} // namespace PlatformItalicWindowsTests
