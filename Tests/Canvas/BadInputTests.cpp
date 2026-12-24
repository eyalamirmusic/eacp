#include "BadInputScenes.h"

#include <eacp/Canvas/Edges.h>
#include <eacp/Canvas/Flatten.h>
#include <eacp/Canvas/Glyph.h>
#include <eacp/Canvas/Gradient.h>
#include <eacp/Canvas/Hairline.h>
#include <eacp/Canvas/RectRaster.h>
#include <eacp/Canvas/Stroke.h>
#include <eacp/Core/Threads/Thread.h>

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

auto tScenes = nano::test("Canvas/BadInput/scenesDrawTheirEquivalents") = []
{
    for (const auto& c: badInputCases)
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
};

// Runs `work` on its own thread and fails if it takes more than `seconds`,
// leaving it running rather than hanging the suite.
template <typename Work>
void checkFinishesWithin(const std::string& what, double seconds, Work work)
{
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

    auto start = std::chrono::steady_clock::now();

    while (!shared->done)
    {
        auto elapsed =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start)
                .count();

        if (elapsed > seconds)
        {
            nano::check(false,
                        Strings::format("{} takes more than {} s", what, seconds));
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
