#include "BadInputScenes.h"

#include <eacp/Canvas/Edges.h>
#include <eacp/Canvas/Flatten.h>
#include <eacp/Canvas/Glyph.h>
#include <eacp/Canvas/Gradient.h>
#include <eacp/Canvas/Hairline.h>
#include <eacp/Canvas/ParallelRasterizer.h>
#include <eacp/Canvas/RectRaster.h>
#include <eacp/Canvas/Stroke.h>
#include <eacp/Core/Threads/Thread.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>

using namespace CanvasTesting;
using namespace CanvasBadInputScenes;

namespace BadInputTests
{
bool isBlank(const Mask& mask)
{
    for (auto value: mask.pixels)
        if (value != 0)
            return false;

    return true;
}

int differingBytes(const Vector<std::uint8_t>& a, const Vector<std::uint8_t>& b)
{
    if (a.size() != b.size())
        return -1;

    auto count = 0;

    for (auto i = 0; i < (int) a.size(); ++i)
        count += a[i] != b[i] ? 1 : 0;

    return count;
}

void checkDrawsItsEquivalent(const BadInputCase& c)
{
    auto bad = badSceneOf(c);
    auto same = sameSceneOf(c);
    auto badBytes = replayBytes(bad, {});
    auto sameBytes = replayBytes(same, {});
    nano::check(badBytes.has_value() && sameBytes.has_value(),
                bad.name + " is drawn");

    if (badBytes && sameBytes)
        nano::check(
            badBytes->first == sameBytes->first,
            Strings::format("{} draws what {} draws: {} bytes differ",
                            bad.name,
                            same.name,
                            differingBytes(badBytes->first, sameBytes->first)));
}

auto tScenes = nano::test("Canvas/BadInput/scenesDrawTheirEquivalents") = []
{
    for (const auto& c: badInputCases)
        checkDrawsItsEquivalent(c);
};

auto tGlyphShadow = nano::test("Canvas/BadInput/glyphShadowAlpha") = []
{
    auto opaque = bytesOf(shadowedGlyph(ColorCanvas {32, 32}, 1.0));
    auto none = bytesOf(shadowedGlyph(ColorCanvas {32, 32}, 0.0));
    nano::check(opaque != none, "a glyph casts a shadow");
    nano::check(bytesOf(shadowedGlyph(ColorCanvas {32, 32}, 5.0)) == opaque,
                "a shadow alpha of 5 draws as 1");
    nano::check(bytesOf(shadowedGlyph(ColorCanvas {32, 32}, NAN)) == none,
                "a NaN shadow alpha casts nothing");
};

// Runs `work` on its own thread and fails if it takes more than `seconds`,
// leaving it running rather than hanging the suite. Without threads it runs
// here, and work that never ends is left to the suite's own time limit.
template <typename Work>
void checkFinishesWithin(const std::string& what, double seconds, Work work)
{
    auto start = std::chrono::steady_clock::now();
    auto isLate = [start, seconds]
    {
        auto elapsed = std::chrono::steady_clock::now() - start;
        return std::chrono::duration<double>(elapsed).count() > seconds;
    };
    auto tooLong = Strings::format("{} takes more than {} s", what, seconds);

    if (!Platform::hasThreads())
    {
        auto passed = work();
        nano::check(!isLate(), tooLong);
        nano::check(passed, what + " gives the expected result");
        return;
    }

    struct Shared
    {
        std::atomic<bool> done {false};
        std::atomic<bool> passed {false};
    };

    auto shared = std::make_shared<Shared>();
    Threads::launch(
        [shared, work]
        {
            shared->passed = work();
            shared->done = true;
        },
        Threads::ThreadOptions {.name = "BadInput deadline",
                                .joinAtShutdown = false});

    while (!shared->done)
    {
        if (isLate())
        {
            nano::check(false, tooLong);
            return;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    nano::check(shared->passed.load(), what + " gives the expected result");
}

Path line(Point from, Point to)
{
    auto path = Path {};
    path.moveTo(from);
    path.lineTo(to);
    return path;
}

std::size_t elementCount(const Path& path)
{
    return path.getElements().size();
}

struct EndlessDash
{
    const char* name;
    Vector<double> dashes;
    double phase;
    Path path;
};

auto tEndlessDashes = nano::test("Canvas/BadInput/dashesEnd") = []
{
    auto shortLine = line({2.0, 16.0}, {30.0, 16.0});
    auto longLine = line({-1e12, 16.0}, {1e12, 16.0});
    auto cases = Vector<EndlessDash> {
        {"tiny", {1e-300, 1e-300}, 0.0, shortLine},
        {"denormal", {5e-324, 5e-324}, 0.0, shortLine},
        {"millionth", {1e-6, 1e-6}, 0.0, shortLine},
        {"nanPhase", {2.0, 2.0}, NAN, shortLine},
        {"infPhase", {2.0, 2.0}, INFINITY, shortLine},
        {"negativeInfPhase", {2.0, 2.0}, -INFINITY, shortLine},
        {"longLine", {1.0, 1.0}, 0.0, longLine},
        {"tinyOdd", {1e-300}, 1e300, longLine},
    };

    for (const auto& dash: cases)
    {
        auto name = std::string {"dash "} + dash.name;
        checkFinishesWithin(
            name + ": dashPath",
            20.0,
            [dash]
            {
                auto dashed = dashPath(dash.path, dash.dashes, dash.phase);
                return elementCount(dashed) == elementCount(dash.path);
            });

        checkFinishesWithin(name + ": a thin stroke",
                            20.0,
                            [dash]
                            {
                                auto style = StrokeStyle {};
                                style.dashes = dash.dashes;
                                style.dashPhase = dash.phase;
                                auto stroke = deviceStroke(dash.path, style, {});
                                return stroke && stroke->thin
                                       && stroke->hairlines.size() == 1;
                            });

        checkFinishesWithin(name + ": a wide stroke",
                            20.0,
                            [dash]
                            {
                                auto style = StrokeStyle {};
                                style.width = 3.0;
                                style.dashes = dash.dashes;
                                style.dashPhase = dash.phase;
                                auto outline = strokeOutline(dash.path, style);
                                auto solid = style;
                                solid.dashes.clear();
                                return elementCount(outline)
                                       == elementCount(
                                           strokeOutline(dash.path, solid));
                            });
    }
};

auto tDashLimit = nano::test("Canvas/BadInput/dashCountLimit") = []
{
    // largestDashCount counts dashes and gaps.
    auto path = line({0.0, 0.0}, {largestDashCount / 2.0, 0.0});
    auto atLimit = dashPath(path, {0.5, 0.5}, 0.0);
    auto pastLimit = dashPath(path, {0.49, 0.49}, 0.0);
    nano::check(elementCount(atLimit) == (std::size_t) largestDashCount,
                "a path of largestDashCount dashes and gaps is dashed");
    nano::check(elementCount(pastLimit) == 2, "a path of more is solid");
};

Transform scaleBy(double x, double y)
{
    return {x, 0.0, 0.0, y, 0.0, 0.0};
}

bool strokesSolid(const StrokeStyle& style, const Path& path, const Transform& t)
{
    auto dashed = deviceStroke(path, style, t);
    auto solid = style;
    solid.dashes.clear();
    auto undashed = deviceStroke(path, solid, t);
    return dashed && undashed
           && elementCount(dashed->outline) == elementCount(undashed->outline);
}

auto tFineDashes = nano::test("Canvas/BadInput/fineDashesAreSolid") = []
{
    auto path = line({2.0, 16.0}, {30.0, 16.0});
    auto style = StrokeStyle {};
    style.width = 4.0;

    style.dashes = {0.45, 0.45};
    nano::check(strokesSolid(style, path, {}), "0.45 0.45 is solid");
    style.dashes = {0.5, 0.5};
    nano::check(!strokesSolid(style, path, {}), "0.5 0.5 is dashed");
    style.dashes = {0.9};
    nano::check(strokesSolid(style, path, {}), "0.9 alone is solid");
    style.dashes = {1.0};
    nano::check(!strokesSolid(style, path, {}), "1 alone is dashed");

    style.dashes = {0.2, 0.2};
    nano::check(!strokesSolid(style, path, scaleBy(4.0, 4.0)),
                "0.2 0.2 scaled by 4 is dashed");
    nano::check(!strokesSolid(style, path, scaleBy(4.0, 0.5)),
                "0.2 0.2 stretched by 4 along the line is dashed");
    nano::check(strokesSolid(style, path, scaleBy(0.5, 4.0)),
                "0.2 0.2 stretched by 4 across the line is solid");
};

auto tGlyphs = nano::test("Canvas/BadInput/glyphs") = []
{
    for (const auto& glyph: badGlyphs)
    {
        auto style = GlyphStyle {};
        style.size = glyph.size;
        style.outlineEm = glyph.outlineEm;

        auto alpha = AlphaCanvas {32, 32};
        alpha.fillGlyph(squareGlyph(), style, glyph.pen);
        nano::check(isBlank(alpha.getMask()),
                    std::string {glyph.name} + " draws nothing");

        auto color = ColorCanvas {32, 32};
        color.fillGlyph(squareGlyph(), style, glyph.pen);
        auto blank = true;

        for (const auto& pixel: color.getBitmap().pixels)
            blank = blank && pixel.a == 0;

        nano::check(blank, std::string {glyph.name} + " draws nothing in colour");
    }

    auto good = GlyphStyle {};
    good.size = 17.0;
    auto canvas = AlphaCanvas {32, 32};
    canvas.fillGlyph(squareGlyph(), good, {8.0, 8.0});
    nano::check(!isBlank(canvas.getMask()), "a good glyph is drawn");
};

// Above the line from the pen that rises 3 pixels in 1, with a far curved side.
Path steepGlyph()
{
    auto outline = Path {};
    outline.moveTo({0.0, 0.0});
    outline.lineTo({2048.0, 6144.0});
    outline.quadTo({1024.0, 8192.0}, {0.0, 6144.0});
    outline.close();
    return outline;
}

Mask glyphMask(const Path& outline, double size)
{
    auto style = GlyphStyle {};
    style.size = size;
    auto canvas = AlphaCanvas {32, 32};
    canvas.fillGlyph(outline, style, {8.0, 8.0});
    return canvas.getMask();
}

auto tHugeGlyphs = nano::test("Canvas/BadInput/hugeGlyphs") = []
{
    auto expected = glyphMask(steepGlyph(), 1024.0);
    nano::check(!isBlank(expected), "the glyph the huge ones match is drawn");

    for (auto size: {1e6, 1e9, 1e12, 1e18, 1e300})
    {
        auto keepsItsSlope = [size, expected]
        { return glyphMask(steepGlyph(), size).pixels == expected.pixels; };
        checkFinishesWithin(
            Strings::format("a glyph of size {}", size), 20.0, keepsItsSlope);

        auto leavesTheBitmap = [size]
        { return isBlank(glyphMask(squareGlyph(), size)); };
        checkFinishesWithin(
            Strings::format("a glyph starting far off, size {}", size),
            20.0,
            leavesTheBitmap);
    }
};

auto tFarPaths = nano::test("Canvas/BadInput/farPathsKeepTheirSlope") = []
{
    auto maskReaching = [](double reach)
    {
        auto path = Path {};
        path.moveTo({8.0, 8.0});
        path.lineTo({8.0 + reach, 8.0 + 3.0 * reach});
        path.lineTo({8.0, 8.0 + 3.0 * reach});
        path.close();
        auto canvas = AlphaCanvas {32, 32};
        canvas.fill(path);
        return canvas.getMask();
    };

    auto expected = maskReaching(1024.0);

    for (auto reach: {1e9, 1e12, 1e18, 1e300})
        nano::check(maskReaching(reach).pixels == expected.pixels,
                    Strings::format("a path reaching {} keeps its slope", reach));
};

auto tPhases = nano::test("Canvas/BadInput/subpixelPhases") = []
{
    nano::check(subpixelPhases(NAN) == 5, "NaN size: 5 phases");
    nano::check(subpixelPhases(1e-300) == 5, "tiny size: 5 phases");
    nano::check(subpixelPhases(-3.0) == 5, "negative size: 5 phases");
    nano::check(subpixelPhases(INFINITY) == 1, "infinite size: 1 phase");
    nano::check(subpixelPhases(1e300) == 1, "huge size: 1 phase");
};

template <typename Make>
bool throwsLengthError(Make make)
{
    try
    {
        make();
    }
    catch (const std::length_error&)
    {
        return true;
    }

    return false;
}

auto tBitmapSizes = nano::test("Canvas/BadInput/bitmapSizes") = []
{
    nano::check(throwsLengthError([] { Mask {-1, 4}; }), "Mask -1 x 4 throws");
    nano::check(throwsLengthError([] { Mask {4, -1}; }), "Mask 4 x -1 throws");
    nano::check(throwsLengthError([] { Mask {65536, 65536}; }),
                "Mask of 2^32 pixels throws");
    nano::check(throwsLengthError([] { ColorBitmap {-1, 4}; }),
                "ColorBitmap -1 x 4 throws");
    nano::check(throwsLengthError([] { ColorBitmap {65536, 65536}; }),
                "ColorBitmap of 2^32 pixels throws");
    nano::check(bitmapPixelCount(0, 0) == 0, "0 x 0 holds no pixels");
    nano::check(bitmapPixelCount(46341, 46340) == 46341u * 46340u,
                "46341 x 46340 is below 2^31");

    auto empty = AlphaCanvas {0, 0};
    empty.fill(line({0.0, 0.0}, {1.0, 1.0}));
    nano::check(empty.getMask().pixels.empty(), "a 0 x 0 canvas draws");
};

auto tParts = nano::test("Canvas/BadInput/parts") = []
{
    nano::check(snapToSubpixel(NAN) == 0, "snapToSubpixel(NaN) is 0");
    nano::check(snapToSubpixel(INFINITY) == snapToSubpixel(1e300),
                "snapToSubpixel(inf) is clamped");
    nano::check(snapToSubpixel(-INFINITY) == -snapToSubpixel(INFINITY),
                "snapToSubpixel(-inf) is clamped");

    auto curve = Path {};
    curve.moveTo({0.0, 0.0});
    curve.cubicTo({10.0, 30.0}, {20.0, -30.0}, {30.0, 0.0});
    auto withNan = curve;
    withNan.lineTo({NAN, 4.0});
    nano::check(flatten(withNan).empty(), "a NaN path flattens to nothing");

    for (auto tolerance: {0.0, -1.0, (double) NAN})
    {
        auto polygons = flatten(curve, tolerance);
        nano::check(
            polygons.size() == 1 && polygons[0].size() == 65537,
            Strings::format("tolerance {} halves to the depth limit", tolerance));
    }

    nano::check(unitInterval(NAN) == 0.0 && unitInterval(-INFINITY) == 0.0
                    && unitInterval(INFINITY) == 1.0 && unitInterval(0.25) == 0.25,
                "unitInterval");

    nano::check(GradientRamp::cellCountFor(INFINITY) == largestGradientCells + 1,
                "an infinite length needs too many cells");
    nano::check(GradientRamp::cellCountFor(NAN) == largestGradientCells + 1,
                "a NaN length needs too many cells");
    nano::check(sampleOf(NAN, 256).place == GradientSample::Place::beforeStart,
                "NaN t samples before the start");

    auto ramp =
        GradientRamp {{{NAN, 1.0, 0.0, 0.0, 1.0}, {1.0, 0.0, 0.0, 1.0, 1.0}}, -5};
    nano::check(ramp.getCellCount() == 0, "a negative cell count is 0");

    nano::check(isBlank(rasterizeFillRect({NAN, 0.0, 10.0, 10.0}, 16, 16)),
                "a NaN rect fills nothing");
    nano::check(!isBlank(rasterizeFillRect({0.0, 0.0, INFINITY, 10.0}, 16, 16)),
                "an infinite rect fills");

    auto far = hairlineStroke(
        {Polyline {{0.0, 1e12}, {30.0, 1e12 + 7.0}}}, 1.0, 0.0, 32, 32);
    nano::check(far.segments.empty() && far.rectangles.empty(),
                "a hairline far off the bitmap has no segments");

    auto nanLine =
        hairlineStroke({Polyline {{0.0, 4.0}, {NAN, 20.0}}}, 1.0, 0.0, 32, 32);
    nano::check(nanLine.segments.empty() && nanLine.rectangles.empty(),
                "a NaN hairline has no segments");

    nano::check(hasWholeSides({-1e300, -1e17, 2e300, 2e17}), "huge sides are whole");
    nano::check(hasWholeSides({8.0, 8.0, INFINITY, 1e300}),
                "an infinite side is whole");
    nano::check(!hasWholeSides({8.5, 8.0, 1e300, 1e300}),
                "a huge rect with a side inside a pixel is not whole");
};

auto tNanWork = nano::test("Canvas/BadInput/nanWorkInParallel") = []
{
    auto nanShape = DeviceStroke {};
    nanShape.outline.addRect({4.0, NAN, 20.0, 20.0});
    auto goodShape = DeviceStroke {};
    goodShape.outline.addRect({4.5, 4.5, 20.0, 20.0});
    auto good = rasterize(goodShape.outline, FillRule::evenOdd, 32, 32);

    // Its height is below 1/4096 pixel, so its one bad side makes no pieces.
    auto nanPolygons =
        Vector<Polygon> {Polygon {{1.0, 4.0}, {NAN, 4.00001}, {9.0, 4.0}}};

    for (auto nanoseconds: {0.0, 1.0, 20'000.0})
    {
        auto rasterizer = ParallelRasterizer {{8, nanoseconds}};
        auto masks = rasterizer.rasterize({{nanShape, FillRule::evenOdd, 32, 32},
                                           {goodShape, FillRule::evenOdd, 32, 32}});
        nano::check(masks.size() == 2 && isBlank(masks[0]),
                    "a NaN path among others draws nothing");
        nano::check(masks.size() == 2 && masks[1].pixels == good.pixels,
                    "the path after a NaN one is drawn");

        auto pieces = EdgePieces {};
        rasterizer.buildEdges({{nanPolygons, 32, 32, pieces}});
        nano::check(pieces.pieces.empty(), "a flat NaN polygon has no pieces");
    }
};

struct RawPolygonCase
{
    std::string name;
    Polygon polygon;
};

Vector<RawPolygonCase> nonFinitePolygons()
{
    return {{"NaN point", {{4.0, 3.0}, {NAN, NAN}, {27.0, 28.0}, {6.0, 29.0}}},
            {"NaN x", {{4.0, 3.0}, {NAN, 17.0}, {27.0, 28.0}}},
            {"NaN y", {{4.0, 3.0}, {20.0, NAN}, {27.0, 28.0}}},
            {"NaN box", {{NAN, 4.0}, {20.0, 4.0}, {20.0, 20.0}, {NAN, 20.0}}},
            {"infinite x", {{4.0, 3.0}, {INFINITY, 17.0}, {27.0, 28.0}}},
            {"infinite y", {{4.0, 3.0}, {20.0, -INFINITY}, {27.0, 28.0}}},
            {"infinite box",
             {{4.0, 4.0}, {INFINITY, 4.0}, {INFINITY, 20.0}, {4.0, 20.0}}}};
}

Vector<RawPolygonCase> hugePolygonsOffBitmap()
{
    return {{"1e300 to the right", {{1e300, 5.0}, {1e301, 9.0}, {1e300, 20.0}}},
            {"1e308 above", {{5.0, 1e307}, {1e308, 1e308}, {-1e308, 1e308}}}};
}

Vector<Polygon> polygonsAround(const Polygon& middle)
{
    return {{{2.5, 2.25}, {29.0, 6.0}, {11.0, 24.5}},
            middle,
            {{8.0, 9.0}, {30.5, 12.0}, {25.0, 30.0}, {9.0, 27.0}}};
}

Mask maskOfPieces(const Vector<Polygon>& polygons)
{
    return accumulateCoverage(buildEdgePieces(polygons, 32, 32), FillRule::nonZero);
}

bool batchDrawsAs(const Polygon& polygon, const Mask& expected, double nanoseconds)
{
    auto alone = Vector<Polygon> {polygon};
    auto among = polygonsAround(polygon);
    auto without = polygonsAround({});
    auto aloneExpected = maskOfPieces(alone);
    auto withoutExpected = maskOfPieces(without);
    auto results = Vector<EdgePieces> {};
    results.resize(4);

    auto rasterizer = ParallelRasterizer {{8, nanoseconds}};
    rasterizer.buildEdges({{without, 32, 32, results[0]},
                           {alone, 32, 32, results[1]},
                           {among, 32, 32, results[2]},
                           {without, 32, 32, results[3]}});

    auto maskOf = [&](int index)
    { return accumulateCoverage(results[index], FillRule::nonZero).pixels; };

    return maskOf(0) == withoutExpected.pixels && maskOf(1) == aloneExpected.pixels
           && maskOf(2) == expected.pixels && maskOf(3) == withoutExpected.pixels;
}

bool everyRouteDraws(const Polygon& polygon,
                     const Mask& aloneExpected,
                     const Mask& amongExpected)
{
    auto alone = Vector<Polygon> {polygon};
    auto among = polygonsAround(polygon);
    auto same =
        rasterize(alone, FillRule::nonZero, 32, 32).pixels == aloneExpected.pixels
        && maskOfPieces(alone).pixels == aloneExpected.pixels
        && rasterize(among, FillRule::nonZero, 32, 32).pixels == amongExpected.pixels
        && maskOfPieces(among).pixels == amongExpected.pixels;

    for (auto nanoseconds: {0.0, 1.0, 20'000.0})
        same = same && batchDrawsAs(polygon, amongExpected, nanoseconds);

    return same;
}

auto tRawPolygons = nano::test("Canvas/BadInput/rawPolygons") = []
{
    auto blank = Mask {32, 32};
    auto without = maskOfPieces(polygonsAround({}));
    nano::check(!isBlank(without), "the polygons around the bad one draw");

    auto checkDrawsNothing = [&](const Vector<RawPolygonCase>& cases)
    {
        for (const auto& c: cases)
        {
            auto drawsNothing = [polygon = c.polygon, blank, without]
            { return everyRouteDraws(polygon, blank, without); };
            checkFinishesWithin(c.name, 10.0, drawsNothing);
        }
    };
    checkDrawsNothing(nonFinitePolygons());
    checkDrawsNothing(hugePolygonsOffBitmap());

    auto full = Mask {32, 32};
    std::fill(full.pixels.begin(), full.pixels.end(), std::uint8_t {255});

    for (auto far: {1e12, 1e300, 1e308})
    {
        auto around = Polygon {{-far, -far}, {far, -far}, {0.0, far}};
        auto coversAll = [around, full]
        { return everyRouteDraws(around, full, full); };
        checkFinishesWithin(
            Strings::format("a triangle reaching {}", far), 10.0, coversAll);
    }
};

// HairlineKernel's centre: 32 bits, the step and the first centre in 12-bit
// halves.
HairlineCentre kernelCentre(const HairlineSegment& segment, std::int32_t k)
{
    constexpr auto half = hairlinePositionBits / 2;
    constexpr auto halfMask = (1 << half) - 1;
    auto fractionPart = (k * (segment.stepFraction >> half)
                         + ((k * (segment.stepFraction & halfMask)) >> half))
                        >> half;
    auto rest = (segment.centre & halfMask) + k * (segment.stepWhole & halfMask)
                + fractionPart;
    auto scaled =
        (segment.centre >> half) + k * (segment.stepWhole >> half) + (rest >> half);
    return {segment.origin + (scaled >> half),
            ((scaled & halfMask) << half) | (rest & halfMask)};
}

HairlineCentre exactCentre(const HairlineSegment& segment, std::int64_t k)
{
    auto position = segment.centre + k * segment.stepWhole
                    + k * segment.stepFraction / hairlineOne;
    auto rows = position >= 0 ? position / hairlineOne
                              : -((hairlineOne - 1 - position) / hairlineOne);
    return {(std::int32_t) (segment.origin + rows),
            (std::int32_t) (position - rows * hairlineOne)};
}

bool sameCentre(HairlineCentre a, HairlineCentre b)
{
    return a.row == b.row && a.fraction == b.fraction;
}

auto tHairlineCentre = nano::test("Canvas/BadInput/hairlineCentreOfAnyColumn") = []
{
    constexpr auto one = hairlineOne;
    constexpr auto largestStep = 524286;
    auto extremes = Vector<HairlineSegment> {};

    for (auto centre: {0, one / 2, one - 1, one})
        for (auto whole: {0, 4095, one - 1, one, -one, -1, -4097})
            for (auto fraction: {0, 4095, one - 1})
            {
                auto segment = HairlineSegment {};
                segment.origin = 100;
                segment.centre = centre;
                segment.stepWhole = whole;
                segment.stepFraction = fraction;
                extremes.add(segment);
            }

    auto failures = 0;

    for (const auto& segment: extremes)
        for (auto k: {0, 1, 32767, 520000, 524100, largestStep})
        {
            auto exact = exactCentre(segment, k);
            auto same = sameCentre(hairlineCentre(segment, k), exact)
                        && sameCentre(kernelCentre(segment, k), exact);
            failures += same ? 0 : 1;
        }

    nano::check(failures == 0,
                Strings::format("{} centres differ from the exact one", failures));

    auto far = HairlineSegment {};
    far.centre = one - 1;
    far.stepWhole = one - 1;
    far.stepFraction = one - 1;
    auto centre = hairlineCentre(far, 1 << 29);
    nano::check(sameCentre(centre, exactCentre(far, 1 << 29)),
                "column 2^29 is exact on the CPU");
    nano::check(hairlineCentre(far, 2147483647).row == 1 << 30,
                "a row past 2^30 is clamped");
};

auto tWideThinLines = nano::test("Canvas/BadInput/wideThinLines") = []
{
    for (auto tall: {false, true})
    {
        auto line = wideThinLine(tall);
        auto canvas = AlphaCanvas {line.width, line.height};
        canvas.stroke(line.path, StrokeStyle {}, {});
        nano::check(reachesItsEnd(canvas.getMask(), tall),
                    tall ? "a line down 524287 rows is drawn to its end"
                         : "a line across 524287 columns is drawn to its end");
    }
};
} // namespace BadInputTests
