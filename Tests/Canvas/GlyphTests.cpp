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

const auto dejaVuZones = GlyphZones {1147.0, 1493.0, 2524.0};

FittedZones dejaVuFit(double size, double thickening = 0.0)
{
    auto scale = size / 2048.0;
    return fitZones(dejaVuZones.xHeightTop * scale,
                    dejaVuZones.capTop * scale,
                    dejaVuZones.fontTop * scale,
                    size,
                    thickening);
}

bool near(double a, double b)
{
    return std::abs(a - b) < 1e-9;
}

auto tFittedSizes = nano::test("Canvas/Glyph/fittedSizesAreWhole7To18") = []
{
    nano::check(isFittedSize(7.0));
    nano::check(isFittedSize(12.0));
    nano::check(isFittedSize(18.0));
    nano::check(!isFittedSize(6.0));
    nano::check(!isFittedSize(19.0));
    nano::check(!isFittedSize(12.5));
    nano::check(!isFittedSize(12.0 + 1e-12));
};

auto tFitDecisions = nano::test("Canvas/Glyph/zoneDecisions") = []
{
    auto at13 = dejaVuFit(13.0);
    nano::check(at13.fittedXHeight == 8.0);
    nano::check(at13.fittedCapHeight == 10.0);

    auto at10 = dejaVuFit(10.0);
    nano::check(at10.fittedXHeight == 6.0);
    nano::check(at10.fittedCapHeight == 8.0);

    auto thickening = 2 * smoothingOutset(10.0, 1);
    auto smoothed10 = dejaVuFit(10.0, thickening);
    nano::check(smoothed10.fittedXHeight == 6.0);
    nano::check(near(smoothed10.fittedCapHeight, smoothed10.capHeight + thickening));

    auto smoothed11 = dejaVuFit(11.0, 2 * smoothingOutset(11.0, 1));
    nano::check(smoothed11.fittedXHeight == 6.0);
    nano::check(smoothed11.fittedCapHeight == 8.0);
};

auto tFitMap = nano::test("Canvas/Glyph/fitMapIsPiecewiseLinear") = []
{
    auto zones = dejaVuFit(13.0);
    auto band = (zones.capHeight - zones.xHeight) / 2;

    nano::check(fitHeight(zones, -2.0) == -2.0);
    nano::check(fitHeight(zones, band) == band);
    nano::check(near(fitHeight(zones, zones.xHeight), 8.0));
    nano::check(
        near(fitHeight(zones, (band + zones.xHeight) / 2), (band + 8.0) / 2));
    nano::check(near(fitHeight(zones, zones.xHeight + band),
                     zones.xHeight + band + 10.0 - zones.capHeight));
    nano::check(near(fitHeight(zones, zones.capHeight), 10.0));
    nano::check(near(fitHeight(zones, zones.fontTop), zones.fontTop));

    auto thickening = 2 * smoothingOutset(13.0, 1);
    auto smoothed = dejaVuFit(13.0, thickening);
    nano::check(near(fitHeight(smoothed, smoothed.xHeight), 8.0 - thickening));
    nano::check(near(fitHeight(smoothed, smoothed.capHeight), 10.0 - thickening));
};

auto tFitGlyph = nano::test("Canvas/Glyph/fittingMovesOnlyHeights") = []
{
    auto box = Path {};
    box.moveTo({100, 0});
    box.lineTo({900, 0});
    box.lineTo({900, 1147});
    box.lineTo({100, 1147});
    box.close();

    auto top = [&](double size)
    {
        auto style = GlyphStyle {.size = size, .zones = dejaVuZones};
        auto highest = -1e9;
        auto widest = 0.0;

        auto contours = glyphContours(box, style, {0, 0});

        for (const auto& point: contours[0])
        {
            highest = std::max(highest, point.y);
            widest = std::max(widest, point.x);
        }

        nano::check(near(widest, 900 * size / 2048));
        return highest;
    };

    nano::check(near(top(13.0), 8.0));
    nano::check(near(top(10.0), 6.0));
    nano::check(near(top(12.5), 1147 * 12.5 / 2048));
};

struct SecondFitFont
{
    std::string name;
    GlyphZones zones;

    // The whole pixels the zones move to at sizes 7 to 18; 0 is a cap height
    // left unfitted.
    EA::Array<int, 12> xHeights {};
    EA::Array<int, 12> capHeights {};
};

GlyphZones secondFitZones(double x, double c, double t, double knotWidth)
{
    return {x, c, t, GlyphFit::second, knotWidth};
}

const auto helveticaZones = secondFitZones(1102, 1469, 2297, 85.0 / 2048);
const auto timesZones = secondFitZones(938, 1355, 2604, 37.5 / 2048);
const auto menloZones = secondFitZones(1147, 1493, 2133, 82.5 / 2048);
const auto genevaZones = secondFitZones(1148, 1552, 2859, 83.5 / 2048);

FittedZones secondFit(const GlyphZones& zones, double size)
{
    return *fittedZonesFor({.size = size, .zones = zones});
}

auto tSecondFitDecisions = nano::test("Canvas/Glyph/secondFitDecisions") = []
{
    auto fonts = Vector<SecondFitFont> {
        {"Helvetica",
         helveticaZones,
         {4, 4, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10},
         {0, 0, 7, 0, 8, 9, 0, 0, 11, 12, 12, 13}},
        {"Times",
         timesZones,
         {3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 8},
         {0, 6, 6, 7, 0, 8, 9, 10, 10, 11, 12, 12}},
        {"Menlo",
         menloZones,
         {4, 5, 5, 6, 6, 7, 7, 8, 9, 9, 10, 10},
         {5, 0, 0, 8, 8, 9, 9, 0, 0, 12, 13, 13}},
        {"Geneva",
         genevaZones,
         {4, 5, 5, 6, 6, 7, 7, 8, 9, 9, 10, 10},
         {0, 0, 7, 8, 0, 9, 10, 11, 12, 0, 13, 14}},
    };

    for (const auto& font: fonts)
        for (auto i = 0; i < 12; ++i)
        {
            auto size = 7.0 + i;
            auto fitted = secondFit(font.zones, size);
            auto unfittedCap = font.zones.capTop * size / 2048;
            auto capHeight =
                font.capHeights[i] == 0 ? unfittedCap : font.capHeights[i];
            auto label = Strings::format("{} {}", font.name, size);

            nano::check(near(fitted.fittedXHeight, font.xHeights[i]), label);
            nano::check(near(fitted.fittedCapHeight, capHeight), label);
        }
};

auto tSecondFitRaised = nano::test("Canvas/Glyph/secondFitRaised") = []
{
    // Rounding alone would put the x-height on 6.
    auto fitted = secondFit(helveticaZones, 12.0);
    nano::check(fitted.xHeight < 6.5);
    nano::check(fitted.fittedXHeight == 7.0);
    nano::check(fitted.fittedCapHeight == 9.0);
};

auto tSecondFitPlain = nano::test("Canvas/Glyph/secondFitPlain") = []
{
    // Raising would put the x-height on 9.
    auto fitted = secondFit(helveticaZones, 15.0);
    nano::check(fitted.xHeight + 2 * 0.0151 * 15.0 > 8.5);
    nano::check(fitted.fittedXHeight == 8.0);
    nano::check(fitted.fittedCapHeight == 11.0);
};

auto tSecondFitUnfittedCap = nano::test("Canvas/Glyph/secondFitUnfittedCap") = []
{
    auto fitted = secondFit(menloZones, 8.0);
    nano::check(fitted.fittedXHeight == 5.0);
    nano::check(fitted.fittedCapHeight == fitted.capHeight);
    nano::check(near(fitHeight(fitted, fitted.xHeight), 5.0));
    nano::check(fitHeight(fitted, fitted.upperKnot) == fitted.upperKnot);
    nano::check(fitHeight(fitted, fitted.capHeight) == fitted.capHeight);
};

auto tSecondFitMap = nano::test("Canvas/Glyph/secondFitMap") = []
{
    auto zones = secondFit(helveticaZones, 12.0);
    auto knot = 12.0 * 85.0 / 2048;
    auto capShift = 9.0 - zones.capHeight;

    nano::check(fitHeight(zones, -2.0) == -2.0);
    nano::check(fitHeight(zones, knot) == knot);
    nano::check(near(fitHeight(zones, (knot + zones.xHeight) / 2),
                     (knot + zones.xHeight) / 2 + (7.0 - zones.xHeight) / 2));
    nano::check(near(fitHeight(zones, zones.xHeight), 7.0));
    nano::check(near(fitHeight(zones, zones.capHeight - knot),
                     zones.capHeight - knot + capShift));
    nano::check(near(fitHeight(zones, zones.capHeight), 9.0));
    nano::check(near(fitHeight(zones, (zones.capHeight + zones.fontTop) / 2),
                     (zones.capHeight + zones.fontTop) / 2 + capShift / 2));
    nano::check(near(fitHeight(zones, zones.fontTop), zones.fontTop));
    nano::check(near(fitHeight(zones, zones.fontTop + 3), zones.fontTop + 3));

    auto closeZones = fitZonesSecond(6.0, 6.8, 9.0, 12.0);
    nano::check(near(closeZones.lowerKnot, 0.4));
    nano::check(near(closeZones.upperKnot, 6.4));
};

auto tSecondFitDegenerate = nano::test("Canvas/Glyph/secondFitDegenerateZones") = []
{
    auto size = 12.0;
    auto knot = defaultKnotWidth * size;

    auto staysUnfitted = [&](double x, double c, double t)
    {
        auto zones = fitZonesSecond(x, c, t, size);
        nano::check(zones.fittedXHeight == x);
        nano::check(zones.fittedCapHeight == c);

        for (auto y = -4.0; y < 16.0; y += 0.125)
            nano::check(fitHeight(zones, y) == y);

        for (auto y: {x, c, t, knot})
            nano::check(fitHeight(zones, y) == y);
    };

    staysUnfitted(6.4, 6.4, 9.0);
    staysUnfitted(6.4, 6.4 + 1e-12, 9.0);
    staysUnfitted(6.4, 6.4 + 1e-12, 6.4);
    staysUnfitted(6.4, 5.0, 9.0);
    staysUnfitted(knot, 8.0, 9.0);
    staysUnfitted(knot + 1e-12, 8.0, 9.0);
    staysUnfitted(knot / 2, 8.0, 9.0);
    staysUnfitted(0.0, 8.0, 9.0);
    staysUnfitted(-1.0, 8.0, 9.0);
    staysUnfitted(0.0, 0.0, 0.0);
};

GlyphStyle smoothedSecondStyle(const GlyphZones& zones, double size, int level)
{
    return {
        .size = size, .smoothing = true, .smoothingLevel = level, .zones = zones};
}

struct SmoothedCapDrop
{
    double size = 0.0;
    int fromLevel = 0;
};

auto tSmoothedSecondFitDecisions =
    nano::test("Canvas/Glyph/smoothedSecondFitDecisions") = []
{
    auto check = [](const std::string& name,
                    const GlyphZones& font,
                    const Vector<SmoothedCapDrop>& drops)
    {
        for (auto size = 7.0; size <= 18.0; ++size)
            for (auto level = 0; level <= 4; ++level)
            {
                auto label = Strings::format("{} {} level {}", name, size, level);
                auto thickening = 2 * smoothingOutset(size, level);
                auto plain = secondFit(font, size);
                auto smoothed =
                    *fittedZonesFor(smoothedSecondStyle(font, size, level));
                auto capMoves = plain.fittedCapHeight != plain.capHeight;

                for (const auto& drop: drops)
                    if (drop.size == size && level >= drop.fromLevel)
                        capMoves = false;

                auto capHeight =
                    capMoves ? plain.fittedCapHeight : plain.capHeight + thickening;
                nano::check(smoothed.thickening == thickening, label);
                nano::check(smoothed.fittedXHeight == plain.fittedXHeight, label);
                nano::check(near(smoothed.fittedCapHeight, capHeight), label);
            }
    };

    check("Helvetica", helveticaZones, {{9.0, 0}});
    check("Times", timesZones, {});
    check("Menlo", menloZones, {{7.0, 3}, {10.0, 4}});
    check("Geneva", genevaZones, {{13.0, 1}});
};

auto tSmoothedSecondFitMap = nano::test("Canvas/Glyph/smoothedSecondFitMap") = []
{
    auto zones = *fittedZonesFor(smoothedSecondStyle(helveticaZones, 12.0, 2));
    auto knot = 12.0 * 85.0 / 2048;
    auto x = 12.0 * 1102 / 2048;
    auto c = 12.0 * 1469 / 2048;
    auto t = 12.0 * 2297 / 2048;
    auto thickening = 2 * 12.0 * (0.0058083 + 2 * 0.0025);
    auto xShift = 7.0 - x - thickening;
    auto capShift = 9.0 - c - thickening;
    auto upperKnot = c - knot - thickening;

    nano::check(fitHeight(zones, -2.0) == -2.0);
    nano::check(near(fitHeight(zones, knot), knot));
    nano::check(near(fitHeight(zones, (knot + x) / 2), (knot + x) / 2 + xShift / 2));
    nano::check(near(fitHeight(zones, x), x + xShift));
    nano::check(near(fitHeight(zones, (x + upperKnot) / 2),
                     (x + upperKnot) / 2 + (xShift + capShift) / 2));
    nano::check(near(fitHeight(zones, upperKnot), upperKnot + capShift));
    nano::check(near(fitHeight(zones, c), c + capShift));
    nano::check(near(fitHeight(zones, (c + t) / 2), (c + t) / 2 + capShift / 2));
    nano::check(near(fitHeight(zones, t), t));
};

auto tSmoothedSecondFitCurve =
    nano::test("Canvas/Glyph/smoothedSecondFitMovesPiecesBeforeFlattening") = []
{
    auto dome = Path {};
    dome.moveTo({0, 0});
    dome.lineTo({0, 500});
    dome.quadTo({500, 2204}, {1000, 500});
    dome.lineTo({1000, 0});
    dome.close();

    auto size = 12.0;
    auto style = smoothedSecondStyle(helveticaZones, size, 2);
    auto zones = *fittedZonesFor(style);
    auto outset = smoothingOutset(size, 2);
    auto movedUp = [&](double y) { return fitHeight(zones, y + outset) + outset; };
    auto middle = (movedUp(500 * size / 2048) + movedUp(2204 * size / 2048)) / 2;
    auto highest = 0.0;

    for (const auto& polygon: glyphContours(dome, style, {}))
        for (const auto& point: polygon)
            highest = std::max(highest, point.y);

    nano::check(near(highest, middle));
};

auto tSmoothedSecondFitDegenerate =
    nano::test("Canvas/Glyph/smoothedSecondFitDegenerateZones") = []
{
    auto size = 18.0;
    auto x = 8.9;
    auto c = 9.8;
    auto t = 12.0;
    auto fit = [&](double thickening)
    { return fitZonesSecond(x, c, t, size, defaultKnotWidth, thickening); };

    auto plain = fit(0.0);
    nano::check(plain.fittedXHeight == 9.0);
    nano::check(plain.fittedCapHeight == 10.0);

    auto emptyBand = c - x - plain.lowerKnot;
    auto atEmptyBand = fit(emptyBand);

    for (auto change: {-1e-9, 0.0, 1e-9})
    {
        auto thickening = emptyBand + change;
        auto zones = fit(thickening);
        nano::check(zones.fittedXHeight == 9.0);
        nano::check(zones.fittedCapHeight == c + thickening);

        for (auto y = -4.0; y < 16.0; y += 0.125)
            nano::check(std::abs(fitHeight(zones, y) - fitHeight(atEmptyBand, y))
                        < 1e-7);
    }

    auto negativeBand = fit(emptyBand + 0.15);
    nano::check(negativeBand.fittedCapHeight == c + emptyBand + 0.15);
    nano::check(negativeBand.upperKnot == x);
    nano::check(near(fitHeight(negativeBand, c), c));

    auto staysUnfitted = [&](double xHeight, double capHeight)
    {
        auto zones =
            fitZonesSecond(xHeight, capHeight, t, size, defaultKnotWidth, emptyBand);

        for (auto y = -4.0; y < 16.0; y += 0.125)
            nano::check(near(fitHeight(zones, y), y));
    };

    staysUnfitted(6.4, 6.4);
    staysUnfitted(6.4, 6.4 + 1e-12);
    staysUnfitted(6.4, 5.0);
    staysUnfitted(defaultKnotWidth * size, 8.0);
    staysUnfitted(0.0, 8.0);
};

auto tSecondFitChosen = nano::test("Canvas/Glyph/secondFitIsAskedFor") = []
{
    auto first = helveticaZones;
    first.fit = GlyphFit::first;

    auto sameFit = [](const FittedZones& a, const FittedZones& b)
    {
        return a.fittedXHeight == b.fittedXHeight
               && a.fittedCapHeight == b.fittedCapHeight
               && a.lowerKnot == b.lowerKnot && a.upperKnot == b.upperKnot;
    };

    nano::check(GlyphZones {}.fit == GlyphFit::first);
    nano::check(!sameFit(secondFit(helveticaZones, 12.0), secondFit(first, 12.0)));

    nano::check(
        !sameFit(*fittedZonesFor(smoothedSecondStyle(helveticaZones, 12.0, 2)),
                 *fittedZonesFor(smoothedSecondStyle(first, 12.0, 2))));

    auto unfitted = GlyphStyle {.size = 12.5, .zones = helveticaZones};
    nano::check(!fittedZonesFor(unfitted));
};
} // namespace CanvasGlyphTests
