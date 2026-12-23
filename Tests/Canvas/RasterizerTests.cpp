#include "Common.h"

#include <eacp/Canvas/FixedPoint.h>

using namespace CanvasTesting;
using nano::check;

namespace CanvasRasterizerTests
{
Path rectPath(double x, double y, double width, double height)
{
    auto path = Path {};
    path.addRect({x, y, width, height});
    return path;
}

Path trianglePath(Point a, Point b, Point c)
{
    auto path = Path {};
    path.moveTo(a);
    path.lineTo(b);
    path.lineTo(c);
    path.close();
    return path;
}

int total(const Mask& mask)
{
    auto sum = 0;

    for (auto value: mask.pixels)
        sum += value;

    return sum;
}

auto tCompareFractions = nano::test("Canvas/Rasterizer/fractionsCompareExactly") = []
{
    using FixedPoint::compareFractions;
    constexpr auto big = std::int64_t {1} << 40;
    check(compareFractions(1, 3, 2, 6) == 0);
    check(compareFractions(0, 5, 0, 7) == 0);
    check(compareFractions(0, 5, 1, big) < 0);
    check(compareFractions(big - 1, big, big - 2, big - 1) > 0);
    check(compareFractions(big, big + 1, big + 1, big + 2) < 0);
    check(compareFractions(7, 2, 3, 1) > 0);
};

auto tWholePixels = nano::test("Canvas/Rasterizer/wholePixelRectIsOpaque") = []
{
    auto mask = rasterize(rectPath(1, 1, 2, 2), FillRule::nonZero, 4, 4);
    check(mask.at(1, 1) == 255 && mask.at(2, 2) == 255);
    check(mask.at(0, 0) == 0 && mask.at(3, 3) == 0);
    check(total(mask) == 4 * 255);
};

auto tRowsFromTop = nano::test("Canvas/Rasterizer/rowsAreStoredFromTheTop") = []
{
    auto mask = rasterize(rectPath(0, 0, 1, 1), FillRule::nonZero, 2, 2);
    check(mask.at(0, 1) == 255);
    check(mask.at(0, 0) == 0);
};

auto tHalfDiagonal = nano::test("Canvas/Rasterizer/diagonalHalvesAPixel") = []
{
    auto mask =
        rasterize(trianglePath({0, 0}, {1, 0}, {1, 1}), FillRule::nonZero, 1, 1);
    check(mask.at(0, 0) == 128);
};

auto tSharedEdge = nano::test("Canvas/Rasterizer/sharedEdgeLeavesNoSeam") = []
{
    auto path = Path {};
    path.addRect({0.5, 0, 1, 1});
    path.addRect({1.5, 0, 1, 1});
    auto mask = rasterize(path, FillRule::nonZero, 3, 1);
    check(mask.at(1, 0) == 255);
};

auto tFillRules = nano::test("Canvas/Rasterizer/evenOddEmptiesAnOverlap") = []
{
    auto path = Path {};
    path.addRect({0, 0, 2, 1});
    path.addRect({1, 0, 2, 1});
    auto nonZero = rasterize(path, FillRule::nonZero, 3, 1);
    auto evenOdd = rasterize(path, FillRule::evenOdd, 3, 1);
    check(nonZero.at(1, 0) == 255);
    check(evenOdd.at(1, 0) == 0);
    check(evenOdd.at(0, 0) == 255 && evenOdd.at(2, 0) == 255);
};

auto tOutside = nano::test("Canvas/Rasterizer/coverageLeftOfTheBitmapCounts") = []
{
    auto mask = rasterize(
        trianglePath({-50, 0}, {3, 0}, {-50, 40}), FillRule::nonZero, 4, 4);
    check(mask.at(0, 3) == 255);
    check(mask.at(3, 0) == 0);
};

auto tCurves = nano::test("Canvas/Rasterizer/circleIsDrawnInscribed") = []
{
    auto path = Path {};
    path.addEllipse({2, 2, 20, 20});
    auto mask = rasterize(path, FillRule::nonZero, 24, 24);
    auto inscribedArea = total(mask) / 255.0;
    auto circleArea = 3.14159265 * 100;
    check(inscribedArea < circleArea && inscribedArea > circleArea - 3.0);
};

auto tFlatten = nano::test("Canvas/Rasterizer/flattenedQuadEndsOnItsEndPoint") = []
{
    auto path = Path {};
    path.moveTo({0, 0});
    path.quadTo({10, 20}, {20, 0});
    auto polygons = flatten(path);
    check(polygons.size() == 1);
    check(polygons[0].size() > 3);
    check(polygons[0].back().x == 20 && polygons[0].back().y == 0);
};

auto tFillRect = nano::test("Canvas/Canvas/fillRectTakesOneUnitOffEachSide") = []
{
    auto canvas = AlphaCanvas {2, 1};
    canvas.fillRect({0, 0, 1.5, 1});
    check(canvas.getMask().at(0, 0) == 255);
    check(canvas.getMask().at(1, 0) == 127);
};

auto tClip = nano::test("Canvas/Canvas/clipMultipliesCoverage") = []
{
    auto canvas = AlphaCanvas {2, 1};
    canvas.clip(rectPath(0, 0, 1.5, 1));
    canvas.save();
    canvas.clip(rectPath(1, 0, 1, 1));
    canvas.fill(rectPath(0, 0, 2, 1));
    canvas.restore();
    check(canvas.getMask().at(0, 0) == 0);
    check(canvas.getMask().at(1, 0) == 127);

    canvas.fill(rectPath(0, 0, 2, 1));
    check(canvas.getMask().at(0, 0) == 255);
};

auto tComposite = nano::test("Canvas/Canvas/fillsCompositeSourceOver") = []
{
    auto canvas = AlphaCanvas {1, 1};
    canvas.fill(trianglePath({0, 0}, {1, 0}, {1, 1}));
    canvas.fill(trianglePath({0, 0}, {1, 0}, {1, 1}));
    check(canvas.getMask().at(0, 0) == 128 + 128 * 127 / 255);
};
} // namespace CanvasRasterizerTests
