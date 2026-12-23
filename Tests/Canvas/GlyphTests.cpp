#include "Common.h"

#include <eacp/Canvas/Glyph.h>

using namespace CanvasTesting;

namespace CanvasGlyphTests
{
bool samePoints(const Polygon& got, const Polygon& expected)
{
    if (got.size() != expected.size())
        return false;

    for (auto i = 0; i < got.size(); ++i)
        if (got[i].x != expected[i].x || got[i].y != expected[i].y)
            return false;

    return true;
}

int level(int red, int green, int blue)
{
    return smoothingLevelOf(red / 255.0, green / 255.0, blue / 255.0);
}

auto tPhases = nano::test("Canvas/Glyph/phasesPerPixel") = []
{
    nano::check(subpixelPhases(4.0) == 5);
    nano::check(subpixelPhases(8.3) == 5);
    nano::check(subpixelPhases(8.4) == 4);
    nano::check(subpixelPhases(11.0) == 4);
    nano::check(subpixelPhases(11.2) == 3);
    nano::check(subpixelPhases(16.6) == 3);
    nano::check(subpixelPhases(16.7) == 2);
    nano::check(subpixelPhases(33.3) == 2);
    nano::check(subpixelPhases(33.4) == 1);
    nano::check(subpixelPhases(96.0) == 1);
};

auto tOrigin = nano::test("Canvas/Glyph/originMovesDownOntoAPhase") = []
{
    auto at = [](double x, double y, double size)
    { return glyphOrigin({x, y}, size); };

    nano::check(at(10.2, 3.5, 24).x == 10.0);
    nano::check(at(10.7, 3.5, 24).x == 10.5);
    nano::check(at(10.4995, 3.5, 24).x == 10.5);
    nano::check(at(10.498, 3.5, 24).x == 10.0);
    nano::check(at(10.39, 3.5, 8).x == 10.2);
    nano::check(at(10.5, 3.5, 40).x == 10.0);
    nano::check(at(10.0, 3.5, 24).y == 3.0);
    nano::check(at(10.0, 3.9995, 24).y == 4.0);
    nano::check(at(10.0, 3.998, 24).y == 3.0);
};

auto tLevel = nano::test("Canvas/Glyph/smoothingLevelFromLuminance") = []
{
    nano::check(level(0, 0, 0) == 0);
    nano::check(level(99, 99, 99) == 0);
    nano::check(level(100, 100, 100) == 1);
    nano::check(level(164, 164, 164) == 1);
    nano::check(level(165, 165, 165) == 2);
    nano::check(level(207, 207, 207) == 2);
    nano::check(level(208, 208, 208) == 3);
    nano::check(level(240, 240, 240) == 3);
    nano::check(level(241, 241, 241) == 4);
    nano::check(level(200, 0, 0) == 0);
    nano::check(level(205, 0, 0) == 1);
    nano::check(level(0, 115, 0) == 0);
    nano::check(level(0, 120, 0) == 1);
    nano::check(level(0, 190, 0) == 1);
    nano::check(level(0, 195, 0) == 2);
    nano::check(level(0, 240, 0) == 2);
    nano::check(level(0, 245, 0) == 3);
    nano::check(level(0, 0, 255) == 0);
};

auto tOutset = nano::test("Canvas/Glyph/smoothingOutset") = []
{
    nano::check(std::abs(smoothingOutset(24, 0) - 24 * 0.0058083) < 1e-12);
    nano::check(std::abs(smoothingOutset(10, 4) - 10 * 0.0158083) < 1e-12);
    nano::check(smoothingOutset(64, 0) == 0.3002);
    nano::check(smoothingOutset(24, 4) == 0.3002);
};

auto tSmoothRectangle = nano::test("Canvas/Glyph/smoothingMovesEdgesAndBevels") = []
{
    auto a = 0.25;
    auto counterClockwise = Polygon {{1, 1}, {3, 1}, {3, 2}, {1, 2}};
    auto smoothed = smoothGlyph({counterClockwise}, a);

    nano::check(smoothed.size() == 1);
    nano::check(samePoints(smoothed[0],
                           {{1 - a, 1 + a},
                            {1, 1},
                            {3, 1},
                            {3 + a, 1 + a},
                            {3 + a, 2 + a},
                            {3, 2 + 2 * a},
                            {1, 2 + 2 * a},
                            {1 - a, 2 + a}}));

    auto clockwise = Polygon {{1, 1}, {1, 2}, {3, 2}, {3, 1}};
    auto reversed = smoothGlyph({clockwise}, a);

    nano::check(reversed.size() == 1);
    nano::check(samePoints(reversed[0],
                           {{1, 1},
                            {1 - a, 1 + a},
                            {1 - a, 2 + a},
                            {1, 2 + 2 * a},
                            {3, 2 + 2 * a},
                            {3 + a, 2 + a},
                            {3 + a, 1 + a},
                            {3, 1}}));
};

auto tQuadFlattening = nano::test("Canvas/Glyph/quadsHalveToPointEightPixel") = []
{
    auto flatEnough = Path {};
    flatEnough.moveTo({0, 0});
    flatEnough.quadTo({1, 0.4}, {2, 0});
    flatEnough.close();

    auto bent = Path {};
    bent.moveTo({0, 0});
    bent.quadTo({1, 0.41}, {2, 0});
    bent.close();

    auto style = GlyphStyle {.size = 1.0, .outlineEm = 1.0};
    nano::check(flattenGlyph(flatEnough, style, {0, 0})[0].size() == 2);
    nano::check(flattenGlyph(bent, style, {0, 0})[0].size() == 3);
};
} // namespace CanvasGlyphTests
