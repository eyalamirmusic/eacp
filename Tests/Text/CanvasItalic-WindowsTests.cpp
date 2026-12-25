#include "ItalicLean-Windows.h"

// The canvas engine's italics of variable fonts that Windows installs.

using namespace nano;
using namespace eacp;
using namespace eacp::Text;

namespace CanvasItalicWindowsTests
{
using namespace ItalicLeanWindows;

namespace
{
GlyphRasterizer rasterizerFor(const char* family)
{
    return GlyphRasterizer {{.family = family,
                             .pointSize = 300.f,
                             .scale = 1.f,
                             .engine = GlyphEngine::Canvas}};
}
} // namespace

auto tVariableFontsLean =
    test("CanvasItalicWindows/aVariableFontLeansByTheSharedAngleAtEveryWeight") = []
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
            check(std::abs(italic - syntheticItalicAngle) < 1.0,
                  Strings::format(
                      "{} at {} leans {} degrees", family, weight, italic));
        }
    }
};

auto tWithheldItalicsStand =
    test("CanvasItalicWindows/aVariableFontsWithheldItalicStaysUpright") = []
{
    for (const auto* family: variableFamilies)
        checkWithheldItalicIsUpright(rasterizerFor(family), family);
};

auto tVariableBoldItalicIsHeavier =
    test("CanvasItalicWindows/aVariableFontsBoldItalicIsNotItsRegularItalic") = []
{
    for (const auto* family: variableFamilies)
        checkBoldItalicIsHeavier(rasterizerFor(family), family);
};

auto tLeaningMovesNoAdvance =
    test("CanvasItalicWindows/leaningAVariableFontMovesNoAdvance") = []
{
    for (const auto* family: variableFamilies)
        checkLeaningMovesNoAdvance(rasterizerFor(family), family);
};

auto tFallbacksStaySeparate =
    test("CanvasItalicWindows/aFallbackInAnItalicKeepsItsOwnFace") = []
{
    for (const auto* family: variableFamilies)
        checkFallbackKeepsItsOwnFace(rasterizerFor(family), family);
};
} // namespace CanvasItalicWindowsTests
