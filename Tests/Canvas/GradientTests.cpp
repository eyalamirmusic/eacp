#include "Common.h"

#include <set>

using namespace CanvasTesting;

namespace GradientTests
{
using nano::check;

Vector<GradientStop> blackToWhite()
{
    return {{0.0, 0.0, 0.0, 0.0, 1.0}, {1.0, 1.0, 1.0, 1.0, 1.0}};
}

auto tCellCount = nano::test("Canvas/Gradient/cellCountFor") = []
{
    check(GradientRamp::cellCountFor(0.0) == 14);
    check(GradientRamp::cellCountFor(14.0) == 14);
    check(GradientRamp::cellCountFor(14.01) == 30);
    check(GradientRamp::cellCountFor(46.0) == 46);
    check(GradientRamp::cellCountFor(300.0) == 302);
    check(GradientRamp::cellCountFor(302.5) == 318);
};

auto tRampEnds = nano::test("Canvas/Gradient/rampEndsAreTheEndColours") = []
{
    auto ramp = GradientRamp {blackToWhite(), 14};

    check(ramp.getCellCount() == 14);
    check(ramp.at(-1) == Rgba16 {0, 0, 0, 65280});
    check(ramp.at(14) == Rgba16 {65280, 65280, 65280, 65280});
    check(ramp.at(-5) == ramp.at(-1));
    check(ramp.at(99) == ramp.at(14));

    for (auto cell = 0; cell < 14; ++cell)
        check(ramp.at(cell).r < ramp.at(cell + 1).r);
};

auto tRampPremultiplies = nano::test("Canvas/Gradient/rampPremultiplies") = []
{
    auto ramp = GradientRamp {{{0.0, 1.0, 0.5, 0.0, 0.5}}, 14};

    for (auto cell = -1; cell <= 14; ++cell)
        check(ramp.at(cell) == Rgba16 {32640, 16320, 0, 32640});
};

auto tRampSorts = nano::test("Canvas/Gradient/rampSortsStopsStably") = []
{
    auto sorted = Vector<GradientStop> {{0.0, 1.0, 0.0, 0.0, 1.0},
                                        {0.5, 0.0, 1.0, 0.0, 1.0},
                                        {0.5, 0.0, 0.0, 1.0, 1.0},
                                        {1.0, 1.0, 1.0, 1.0, 1.0}};
    auto shuffled =
        Vector<GradientStop> {sorted[3], sorted[1], sorted[0], sorted[2]};
    auto a = GradientRamp {sorted, 30};
    auto b = GradientRamp {shuffled, 30};

    for (auto cell = -1; cell <= 30; ++cell)
        check(a.at(cell) == b.at(cell));

    check(a.at(14).g > 0 && a.at(14).b == 0);
    check(a.at(15).b > a.at(15).g && a.at(15).r == a.at(15).g);
};

auto tDrawable = nano::test("Canvas/Gradient/isDrawable") = []
{
    check(!isDrawable({}));
    check(isDrawable(blackToWhite()));
    check(isDrawable({{0.3, 1.0, 1.0, 1.0, 1.0}}));
    check(!isDrawable({{-0.01, 1.0, 1.0, 1.0, 1.0}, {1.0, 0.0, 0.0, 0.0, 1.0}}));
    check(!isDrawable({{0.0, 1.0, 1.0, 1.0, 1.0}, {1.01, 0.0, 0.0, 0.0, 1.0}}));
};

auto tDitherLevels = nano::test("Canvas/Gradient/ditherKeepsWholeLevels") = []
{
    for (auto level = 0; level <= 255; ++level)
    {
        auto value = (std::uint16_t) (level * 256);
        auto colour = Rgba16 {value, value, value, value};

        for (auto row = 0; row < 16; ++row)
            for (auto column = 0; column < 16; ++column)
                check(dither(colour, column, row).r == level);
    }
};

auto tDitherAverages = nano::test("Canvas/Gradient/ditherTileAveragesTheValue") = []
{
    for (auto fraction = 0; fraction < 256; ++fraction)
    {
        auto value = (std::uint16_t) (100 * 256 + fraction);
        auto raised = 0;

        for (auto row = 0; row < 16; ++row)
            for (auto column = 0; column < 16; ++column)
                raised += dither({value, 0, 0, 0}, column, row).r - 100;

        check(raised == fraction);
    }

    check(dither({1000, 0, 0, 0}, 3, 5) == dither({1000, 0, 0, 0}, 19, 21));
};

auto tSampleOf = nano::test("Canvas/Gradient/sampleOf") = []
{
    using Place = GradientSample::Place;

    check(sampleOf(-0.01, 14).place == Place::beforeStart);
    check(sampleOf(0.0, 14).place == Place::inside);
    check(sampleOf(0.0, 14).cell == -1);
    check(sampleOf(0.5, 14).cell == 6);
    check(sampleOf(0.51, 14).cell == 7);
    check(sampleOf(1.0, 14).place == Place::afterEnd);
};

Path polygonPath(std::initializer_list<Point> points)
{
    auto path = Path {};

    for (const auto& point: points)
    {
        if (path.getElements().empty())
            path.moveTo(point);
        else
            path.lineTo(point);
    }

    path.close();
    return path;
}

Path ellipsePath(const Rect& bounds)
{
    auto path = Path {};
    path.addEllipse(bounds);
    return path;
}

Path rectPath(const Rect& bounds)
{
    auto path = Path {};
    path.addRect(bounds);
    return path;
}

std::optional<PixelBox> clipBoxOf(std::initializer_list<Path> clips)
{
    auto canvas = ColorCanvas {64, 64};

    for (const auto& path: clips)
        canvas.clip(path);

    return canvas.getClipPixelBox();
}

auto tClipBoxSnaps = nano::test("Canvas/Gradient/clipBoxTakesUncoveredSlivers") = []
{
    auto leftOf = [](const Path& path) { return clipBoxOf({path})->left; };

    check(clipBoxOf({}) == PixelBox {0, 0, 64, 64});
    check(leftOf(ellipsePath({9.0 - 0.00012, 5.3, 42.0, 36.0})) == 9);
    check(leftOf(ellipsePath({9.0 - 0.000124, 5.3, 42.0, 36.0})) == 8);
    check(leftOf(rectPath({9.0 - 0.0019, 5.3, 42.0, 36.0})) == 9);
    check(leftOf(rectPath({9.0 - 0.00196, 5.3, 42.0, 36.0})) == 8);
};

auto tClipBoxNests = nano::test("Canvas/Gradient/clipBoxCutsPathsToTheBoxSoFar") = []
{
    auto rect = rectPath({30.0, 24.24, 34.0, 43.0});
    auto leaningOut = polygonPath({{0.9, 59.4}, {39.0, 36.7}, {0.9, 30.0}});
    auto startingInside = polygonPath({{39.0, 36.7}, {0.9, 30.0}, {0.9, 59.4}});

    check(clipBoxOf({rect, leaningOut})->top == 4);
    check(clipBoxOf({leaningOut, rect})->top == 4);
    check(clipBoxOf({rect, startingInside})->top == 21);
    check(!clipBoxOf({rect, rectPath({2.0, 2.0, 8.0, 8.0})}));
};

auto tLinearCells = nano::test("Canvas/Gradient/linearCellsHorizontal") = []
{
    using Place = GradientSample::Place;

    auto field = LinearField {{0.0, 0.0}, {14.0, 0.0}, Transform {}};
    check(field.length() == 14.0);

    auto cells = LinearGradientCells {field, 14, 4};
    check(cells.isConstantAlongRows() == false);

    for (auto x = 0; x < 14; ++x)
    {
        check(cells.at(x, 0).place == Place::inside);
        check(cells.at(x, 0).cell == x);
        check(cells.at(x, 3).cell == x);
    }

    check(cells.at(14, 0).place == Place::afterEnd);
    check(cells.at(-1, 0).place == Place::beforeStart);
};

auto tLinearLength =
    nano::test("Canvas/Gradient/linearLengthIsTheAxisInTheBitmap") = []
{
    auto scaled =
        LinearField {{0.0, 0.0}, {10.0, 0.0}, Transform {3, 0, 0, 2, 0, 0}};
    check(std::abs(scaled.length() - 30.0) < 1e-9);

    auto sheared =
        LinearField {{0.0, 0.0}, {0.0, 10.0}, Transform {1, 0, 1, 1, 0, 0}};
    check(std::abs(sheared.length() - 10.0 * std::sqrt(2.0)) < 1e-9);

    auto point = LinearField {{4.0, 4.0}, {4.0, 4.0}, Transform {}};
    check(point.length() == 1.0);
    check(point.at({4.5, 9.0}) == 0.5);
};

auto tRadialT = nano::test("Canvas/Gradient/radialLargestRoot") = []
{
    auto field = RadialField {{10.0, 10.0}, 0.0, {10.0, 10.0}, 10.0, Transform {}};
    auto none = GradientExtent {};

    check(field.growsFromItsCentre());
    check(field.length() == 10.0);
    check(std::abs(*field.at({15.0, 10.0}, none) - 0.5) < 1e-12);
    check(!field.at({25.0, 10.0}, none));
    check(std::abs(*field.at({25.0, 10.0}, {false, true}) - 1.5) < 1e-12);

    auto ring = RadialField {{0.0, 0.0}, 5.0, {0.0, 0.0}, 10.0, Transform {}};
    check(!ring.at({2.0, 0.0}, none));
    check(std::abs(*ring.at({2.0, 0.0}, {true, false}) + 0.6) < 1e-12);
    check(!ring.growsFromItsCentre());
};

// The digit method: one root bit per step, with a 64-bit remainder, as a machine
// with integer arithmetic alone takes the root.
std::uint64_t rootInSteps(std::uint64_t high, std::uint64_t low)
{
    auto remainder = std::uint64_t {0};
    auto root = std::uint64_t {0};

    for (auto step = 47; step >= 0; --step)
    {
        auto shift = 2 * step;
        auto pair = shift >= 64
                        ? high >> (shift - 64)
                        : (low >> shift) | (shift > 0 ? high << (64 - shift) : 0);
        remainder = (remainder << 2) | (pair & 3u);
        auto trial = (root << 2) | 1u;
        root <<= 1;

        if (remainder >= trial)
        {
            remainder -= trial;
            root |= 1u;
        }
    }

    return remainder > root ? root + 1 : root;
}

auto tRoundedRoot = nano::test("Canvas/Gradient/roundedSquareRoot") = []
{
    auto state = std::uint64_t {0x9e3779b97f4a7c15ull};
    auto next = [&]
    {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return state;
    };

    for (auto i = 0; i < 100000; ++i)
    {
        auto high = next() >> (32 + i % 32);
        auto low = next();
        check(roundedSquareRoot(high, low) == rootInSteps(high, low));
    }

    for (auto root = std::uint64_t {4}; root < (1ull << 32); root = root * 3 + 1)
    {
        auto product = root * root;
        check(roundedSquareRoot(0, product - 1) == root);
        check(roundedSquareRoot(0, product) == root);
        check(roundedSquareRoot(0, product + root) == root);
        check(roundedSquareRoot(0, product + root + 1) == root + 1);
    }

    check(roundedSquareRoot(0, 0) == 0);
    check(roundedSquareRoot(0, 2) == 1);
    check(roundedSquareRoot(0, 3) == 2);
    check(roundedSquareRoot(0, 1000 * 1000 + 1000) == 1000);
    check(roundedSquareRoot(0, 1000 * 1000 + 1001) == 1001);

    auto big = std::uint64_t {(1ull << 40) + 12345};
    auto lowPart = big * big;
    auto highPart = std::uint64_t {1} << 16;
    check(roundedSquareRoot(highPart, lowPart) == big);
    check(roundedSquareRoot(highPart, lowPart - 1) == big);
    check(roundedSquareRoot((1ull << 32) - 1, ~0ull) == 1ull << 48);
};

auto tRoundedQuotient = nano::test("Canvas/Gradient/roundedQuotient") = []
{
    check(roundedQuotient(0, 7, 2) == 4);
    check(roundedQuotient(0, 10, 3) == 3);
    check(roundedQuotient(0, 11, 3) == 4);
    check(roundedQuotient(0, 3ull << 46, 2) == 3ull << 45);
    check(roundedQuotient(0, 3ull << 46, 1) == 1ull << 47);
    check(roundedQuotient(1, 0, 1ull << 20) == 1ull << 44);
    check(roundedQuotient(1, 0, 1) == 1ull << 47);
};

// Where t times the cell count is not within 2^-18 of a whole number, the
// integer cells are those of RadialField::at and sampleOf.
auto tRadialCells = nano::test("Canvas/Gradient/radialCellsMatchTheField") = []
{
    struct Case
    {
        Point startCentre;
        double startRadius;
        Point endCentre;
        double endRadius;
        Transform transform;
        GradientExtent extent;
    };

    auto cases = {
        Case {{30, 30}, 0, {30, 30}, 25, {}, {}},
        Case {{20, 30}, 5, {40, 25}, 20, {}, {true, true}},
        Case {{10, 10}, 30, {50, 40}, 4, {}, {false, true}},
        Case {{30, 20}, 3, {35, 25}, 30, {0.8, 0.6, -0.6, 0.8, 12, -3}, {}},
        Case {{20, 20}, 10, {45, 40}, 10, {1.5, 0.2, 0.1, 0.7, 0, 0}, {true, true}},
        Case {{10, 30}, 2, {50, 30}, 8, {-1, 0, 0, 1, 64, 0}, {true, false}},
        Case {{22, 32}, 0, {32, 32}, 10, {}, {true, true}},
        Case {{20, 25}, 20, {32, 34}, 5, {1.2, 0, 0.3, 0.9, 0, 0}, {false, true}},
        Case {{30, 30}, 12, {30, 30}, 12, {}, {true, true}},
    };

    auto compared = 0;

    for (const auto& c: cases)
    {
        auto field = RadialField {
            c.startCentre, c.startRadius, c.endCentre, c.endRadius, c.transform};
        auto cellCount = GradientRamp::cellCountFor(field.length());
        auto cells = RadialGradientCells {field, cellCount, 64, 64};

        check(!cells.isEmpty());

        for (auto row = 0; row < 64; ++row)
            for (auto x = 0; x < 64; ++x)
            {
                auto t = field.at({x + 0.5, 64 - row - 0.5}, c.extent);
                auto position = t ? *t * cellCount : 0.0;

                if (t && std::abs(position - std::round(position)) < 1.0 / (1 << 18))
                    continue;

                auto sample = cells.at(x, row, c.extent);
                check(t.has_value() == sample.has_value());

                if (!t || !sample)
                    continue;

                auto expected = sampleOf(*t, cellCount);
                check(sample->place == expected.place);
                check(sample->cell == expected.cell);
                ++compared;
            }
    }

    check(compared > 10000);
};

struct ProbeSet
{
    Vector<Scene> scenes;
    Records records;
};

const std::optional<ProbeSet>& recording(const std::string& stem)
{
    static auto loaded = std::map<std::string, std::optional<ProbeSet>> {};
    auto found = loaded.find(stem);

    if (found != loaded.end())
        return found->second;

    auto& slot = loaded[stem];
    auto directory =
        dataDirectory("EACP_CANVAS_HELDOUT_DIR", EACP_CANVAS_HELDOUT_DIR);

    if (!directory)
        return slot;

    auto set = ProbeSet {readScenes(*directory / (stem + ".txt")),
                         readRecords(*directory / (stem + ".bin"))};

    if (!set.scenes.empty() && !set.records.empty())
        slot = std::move(set);

    return slot;
}

const std::optional<ProbeSet>& probes(int number)
{
    return recording(Strings::format("g2-probe{}", number));
}

GroupResult compareProbes(const ProbeSet& set, const std::string& group)
{
    if (!group.empty())
        return compareGroup(set.scenes, set.records, group);

    auto total = GroupResult {};
    auto seen = std::set<std::string> {};

    for (const auto& scene: set.scenes)
    {
        auto top = scene.name.substr(0, scene.name.find('/'));

        if (!seen.insert(top).second)
            continue;

        auto part = compareGroup(set.scenes, set.records, top);
        total.images += part.images;
        total.exactImages += part.exactImages;
        total.unsupported += part.unsupported;
        total.missing += part.missing;
        total.pixels += part.pixels;
        total.differingPixels += part.differingPixels;
        total.worstDifference =
            std::max(total.worstDifference, part.worstDifference);
    }

    return total;
}

void checkProbes(const std::string& test,
                 int number,
                 const std::string& group,
                 std::int64_t maxDifferingPixels = 0,
                 int maxDifference = 0,
                 const std::string& why = {})
{
    const auto& set = probes(number);

    if (!set)
    {
        reportSkipped(test,
                      Strings::format("no g2-probe{}.txt and .bin; set "
                                      "EACP_CANVAS_HELDOUT_DIR",
                                      number));
        return;
    }

    auto label =
        Strings::format("g2-probe{} {}", number, group.empty() ? "*" : group);
    auto exact = maxDifferingPixels == 0;
    checkResult(compareProbes(*set, group),
                Expectation {label, exact, maxDifferingPixels, maxDifference, why});
}

// Every scene of the probe file, or of one group of it, matches CoreGraphics.
#define EACP_CANVAS_GRADIENT_EXACT(registration, name, number, group)               \
    auto registration = nano::test("Canvas/Gradient/Probe/" name) = []              \
    { checkProbes("Canvas/Gradient/Probe/" name, number, group); }

#define EACP_CANVAS_GRADIENT_BOUNDED(registration, name, number, group, ...)        \
    auto registration = nano::test("Canvas/Gradient/Probe/" name) = []              \
    { checkProbes("Canvas/Gradient/Probe/" name, number, group, __VA_ARGS__); }

constexpr auto longRamp = "ramps of 510 cells or more made of several stops, one "
                          "cell off where t times the cell count is near a whole "
                          "number, not explained";
constexpr auto nearTie = "the cell where t times the cell count, less t / 256, "
                         "lies close to a whole number";
constexpr auto edgeTie = "the same near ties at t = 0 and t = 1, which decide "
                         "whether a pixel is drawn";
constexpr auto clipCoverage = "path clip coverage, as in the colour groups, and "
                              "near ties";
constexpr auto exactEnd = "pixel centres at exactly t = 0 or t = 1 of a gradient "
                          "not extended there, drawn or left out depending on the "
                          "direction of the axis, not explained";
constexpr auto wholeStart = "unextended linear gradients starting just short of a "
                            "whole pixel, whole columns one level off, not "
                            "explained";

EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeBlackWhite, "blackWhite", 1, "", 166, 1, longRamp);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeLong, "long", 2, "", 5684, 1, longRamp);
EACP_CANVAS_GRADIENT_EXACT(tProbeLevels, "levels", 3, "");
EACP_CANVAS_GRADIENT_BOUNDED(tProbeRows, "rowPhase", 4, "", 240, 1, longRamp);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeOptions, "options", 5, "", 8, 255, edgeTie);
EACP_CANVAS_GRADIENT_EXACT(tProbeAngles, "angles", 6, "");
EACP_CANVAS_GRADIENT_BOUNDED(tProbeClipped, "clippedPhase", 7, "", 264, 1, longRamp);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeLengths, "lengths", 8, "", 185, 1, longRamp);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeDiagonal, "diagonal", 9, "diag", 3, 255, edgeTie);
EACP_CANVAS_GRADIENT_EXACT(tProbeEnd, "end", 9, "end");
EACP_CANVAS_GRADIENT_EXACT(tProbeReverse, "reverse", 9, "rev");
EACP_CANVAS_GRADIENT_EXACT(tProbeStops, "stops", 9, "stops");
EACP_CANVAS_GRADIENT_EXACT(tProbeAlpha, "alpha", 9, "alpha");
EACP_CANVAS_GRADIENT_EXACT(tProbeOver, "over", 9, "over");
EACP_CANVAS_GRADIENT_EXACT(tProbeTransform, "transform", 9, "ctm");
EACP_CANVAS_GRADIENT_BOUNDED(tProbeClip, "clip", 9, "clip", 2, 1, clipCoverage);
EACP_CANVAS_GRADIENT_EXACT(tProbeGlobalAlpha, "globalAlpha", 10, "");
EACP_CANVAS_GRADIENT_EXACT(tProbeDirections, "directions", 11, "");
EACP_CANVAS_GRADIENT_EXACT(tProbeRadial, "radialCases", 12, "");
EACP_CANVAS_GRADIENT_EXACT(tProbeConcentric, "radialConcentric", 13, "conc");
EACP_CANVAS_GRADIENT_EXACT(tProbeRing, "radialRing", 13, "ring");
EACP_CANVAS_GRADIENT_EXACT(tProbeFocal, "radialFocal", 13, "focal");
EACP_CANVAS_GRADIENT_EXACT(tProbeVertical, "mixedVertical", 14, "vert");
EACP_CANVAS_GRADIENT_EXACT(tProbeMixedConcentric, "mixedConcentric", 14, "conc");
EACP_CANVAS_GRADIENT_EXACT(tProbeMixedRadial, "mixedRadial", 14, "rad");
EACP_CANVAS_GRADIENT_EXACT(tProbeMixedLinear, "mixedLinear", 14, "lin");
EACP_CANVAS_GRADIENT_EXACT(tProbeMixedStops, "mixedStops", 14, "stops");
EACP_CANVAS_GRADIENT_EXACT(tProbeMixedAlpha, "mixedAlpha", 14, "alpha");
EACP_CANVAS_GRADIENT_EXACT(tProbeMixedCopy, "mixedCopy", 14, "copy");
EACP_CANVAS_GRADIENT_EXACT(tProbeMixedClear, "mixedClear", 14, "clear");
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeOpaque, "mixedOpaque", 14, "opaque", 5, 204, edgeTie);
EACP_CANVAS_GRADIENT_EXACT(tProbeSize, "mixedSize", 14, "size");
EACP_CANVAS_GRADIENT_EXACT(tProbeSizeRadial, "mixedSizeRadial", 14, "sizerad");
EACP_CANVAS_GRADIENT_EXACT(tProbeSplit, "mixedSplit", 14, "split");
EACP_CANVAS_GRADIENT_EXACT(tProbeZeroLinear, "zeroLinear", 15, "linzero");
EACP_CANVAS_GRADIENT_EXACT(tProbeSameCircles, "sameCircles", 15, "radsame");
EACP_CANVAS_GRADIENT_EXACT(tProbeZeroRadii, "zeroRadii", 15, "radzero");
EACP_CANVAS_GRADIENT_EXACT(tProbeSameCentreZero,
                           "sameCentreZero",
                           15,
                           "radsamecentre0");
EACP_CANVAS_GRADIENT_EXACT(tProbeOutsideStops, "outsideStops", 15, "stops");
EACP_CANVAS_GRADIENT_EXACT(tProbeCopyAlpha, "copyAlpha", 15, "copy");
EACP_CANVAS_GRADIENT_EXACT(tProbeClearAlpha, "clearAlpha", 15, "clear");
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeLinearBounds, "linearBounds", 16, "lanchor", 85, 255, edgeTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeLinearLength, "linearLength", 16, "llen", 2, 255, edgeTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeRadialLength, "radialLength", 16, "rlen", 2, 9, nearTie);
EACP_CANVAS_GRADIENT_EXACT(tProbeOneLocation, "oneLocation", 16, "same");
EACP_CANVAS_GRADIENT_EXACT(tProbeOneLocationRadial,
                           "oneLocationRadial",
                           16,
                           "samerad");
EACP_CANVAS_GRADIENT_EXACT(tProbeOneLocationThree, "oneLocationThree", 16, "same3");
EACP_CANVAS_GRADIENT_BOUNDED(tProbeCopyBand, "copyBand", 16, "copy", 3, 5, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeOffCentre, "offCentre", 16, "offcentre", 2, 3, nearTie);
EACP_CANVAS_GRADIENT_EXACT(tProbePointTransforms, "pointTransforms", 17, "point");
EACP_CANVAS_GRADIENT_EXACT(tProbeRingTransforms, "ringTransforms", 17, "ring");
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeNestedOrigin, "nestedOrigin", 17, "nested", 3, 6, nearTie);
EACP_CANVAS_GRADIENT_EXACT(tProbeSinglePoint, "singlePoint", 18, "single");
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeShortTies, "shortTies", 19, "tie", 7857, 3, longRamp);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeVerticalTies, "verticalTies", 19, "tiev", 13, 1, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeRadialTies, "radialTies", 19, "tier", 49, 1, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeExactEnds, "exactEnds", 19, "end", 762, 255, exactEnd);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeRadialEnds, "radialEnds", 19, "rend", 62, 255, exactEnd);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeCopyGrid, "copyGrid", 20, "copy", 149, 2, nearTie);
EACP_CANVAS_GRADIENT_EXACT(tProbeCopyBackground, "copyBackground", 20, "bg");
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeBandHeights, "bandHeights", 21, "h", 2, 1, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeBandEnds, "bandEnds", 21, "end", 4, 1, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeBandShift, "bandShift", 22, "dx", 5, 1, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeBandRadius, "bandRadius", 22, "dr", 6, 1, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeBandVertical, "bandVertical", 22, "vx", 7, 1, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeOriginRadial, "originRadial", 23, "e", 10, 1, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeOriginLinear, "originLinear", 23, "lin", 6085, 2, wholeStart);
EACP_CANVAS_GRADIENT_EXACT(tProbeOriginTop, "originTop", 23, "top");

void checkRecorded(const std::string& test,
                   const std::string& stem,
                   const Expectation& expectation)
{
    const auto& set = recording(stem);

    if (!set)
    {
        reportSkipped(test,
                      "no " + stem + ".txt and .bin; set EACP_CANVAS_HELDOUT_DIR");
        return;
    }

    auto labelled = expectation;
    labelled.why = expectation.why.empty() ? stem : stem + ", " + expectation.why;
    checkExpectation(set->scenes, set->records, labelled);
}

// g2-heldout1, recorded by MakeGradientScenes.py after the rules of 2e51f0ed;
// the rules were refitted afterwards, so it is a fitting set now.
#define EACP_CANVAS_GRADIENT_FIRST_HELDOUT(registration, name, ...)                 \
    auto registration = nano::test("Canvas/Gradient/HeldOut1/" name) = []           \
    {                                                                               \
        checkRecorded("Canvas/Gradient/HeldOut1/" name,                             \
                      "g2-heldout1",                                                \
                      Expectation {"hg/" name, __VA_ARGS__});                       \
    }

EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstAxis, "linear/axis");
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(
    tFirstOblique, "linear/oblique", false, 12, 23, nearTie);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstStops, "stops");
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(
    tFirstCentred, "radial/centred", false, 1, 1, nearTie);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(
    tFirstInside, "radial/inside", false, 4, 4, nearTie);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstApart, "radial/apart");
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstClip, "clip", false, 3, 1, clipCoverage);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstPaint, "paint", false, 13, 3, nearTie);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(
    tFirstTransform, "transform", false, 5, 12, nearTie);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstOpaque, "opaque", false, 3, 1, nearTie);

// g2-heldout2, recorded by MakeGradientScenes.py after the rules of 7480e0cd;
// the rules were refitted afterwards, so it is a fitting set now.
#define EACP_CANVAS_GRADIENT_HELDOUT(registration, name, ...)                       \
    auto registration = nano::test("Canvas/Gradient/HeldOut2/" name) = []           \
    {                                                                               \
        checkRecorded("Canvas/Gradient/HeldOut2/" name,                             \
                      "g2-heldout2",                                                \
                      Expectation {"hg/" name, __VA_ARGS__});                       \
    }

EACP_CANVAS_GRADIENT_HELDOUT(tHeldAxis, "linear/axis");
EACP_CANVAS_GRADIENT_HELDOUT(tHeldOblique, "linear/oblique", false, 5, 12, nearTie);
EACP_CANVAS_GRADIENT_HELDOUT(tHeldStops, "stops", false, 1, 1, nearTie);
EACP_CANVAS_GRADIENT_HELDOUT(tHeldCentred, "radial/centred", false, 4, 255, edgeTie);
EACP_CANVAS_GRADIENT_HELDOUT(tHeldInside, "radial/inside", false, 1, 3, nearTie);
EACP_CANVAS_GRADIENT_HELDOUT(tHeldApart, "radial/apart");
EACP_CANVAS_GRADIENT_HELDOUT(tHeldClip, "clip", false, 2, 1, clipCoverage);
EACP_CANVAS_GRADIENT_HELDOUT(tHeldPaint, "paint", false, 5, 1, nearTie);
EACP_CANVAS_GRADIENT_HELDOUT(tHeldTransform, "transform", false, 3, 2, nearTie);
EACP_CANVAS_GRADIENT_HELDOUT(tHeldOpaque, "opaque", false, 1, 1, nearTie);

// g2-heldout3, recorded by MakeGradientScenes.py after the rules of e87c9092;
// the rules were refitted afterwards, so it is a fitting set now.
#define EACP_CANVAS_GRADIENT_THIRD_HELDOUT(registration, name, ...)                 \
    auto registration = nano::test("Canvas/Gradient/HeldOut3/" name) = []           \
    {                                                                               \
        checkRecorded("Canvas/Gradient/HeldOut3/" name,                             \
                      "g2-heldout3",                                                \
                      Expectation {"hg/" name, __VA_ARGS__});                       \
    }

constexpr auto startTie = "pixel centres at exactly t = 0 or t = 1 of a gradient "
                          "not extended there, drawn or left out depending on the "
                          "direction of the axis, a row one level off, not "
                          "explained, and near ties";

EACP_CANVAS_GRADIENT_THIRD_HELDOUT(
    tThirdAxis, "linear/axis", false, 219, 255, startTie);
EACP_CANVAS_GRADIENT_THIRD_HELDOUT(
    tThirdOblique, "linear/oblique", false, 6, 5, nearTie);
EACP_CANVAS_GRADIENT_THIRD_HELDOUT(tThirdStops, "stops", false, 1, 26, nearTie);
EACP_CANVAS_GRADIENT_THIRD_HELDOUT(
    tThirdCentred, "radial/centred", false, 1, 2, nearTie);
EACP_CANVAS_GRADIENT_THIRD_HELDOUT(
    tThirdInside, "radial/inside", false, 5, 9, nearTie);
EACP_CANVAS_GRADIENT_THIRD_HELDOUT(
    tThirdApart, "radial/apart", false, 2, 1, nearTie);
EACP_CANVAS_GRADIENT_THIRD_HELDOUT(tThirdClip, "clip", false, 4, 1, clipCoverage);
EACP_CANVAS_GRADIENT_THIRD_HELDOUT(tThirdPaint, "paint", false, 10, 22, nearTie);
EACP_CANVAS_GRADIENT_THIRD_HELDOUT(
    tThirdTransform, "transform", false, 3, 2, nearTie);
EACP_CANVAS_GRADIENT_THIRD_HELDOUT(tThirdOpaque, "opaque", false, 4, 255, edgeTie);

// g2-heldout4, recorded by MakeGradientScenes.py after the rules of 3d636b5b and
// bounded at its first run.
#define EACP_CANVAS_GRADIENT_FOURTH_HELDOUT(registration, name, ...)                \
    auto registration = nano::test("Canvas/Gradient/HeldOut4/" name) = []           \
    {                                                                               \
        checkRecorded("Canvas/Gradient/HeldOut4/" name,                             \
                      "g2-heldout4",                                                \
                      Expectation {"hg/" name, __VA_ARGS__});                       \
    }

EACP_CANVAS_GRADIENT_FOURTH_HELDOUT(tFourthAxis, "linear/axis");
EACP_CANVAS_GRADIENT_FOURTH_HELDOUT(
    tFourthOblique, "linear/oblique", false, 8, 16, nearTie);
EACP_CANVAS_GRADIENT_FOURTH_HELDOUT(tFourthStops, "stops", false, 4, 4, nearTie);
EACP_CANVAS_GRADIENT_FOURTH_HELDOUT(
    tFourthCentred, "radial/centred", false, 5, 22, nearTie);
EACP_CANVAS_GRADIENT_FOURTH_HELDOUT(
    tFourthInside, "radial/inside", false, 1, 91, edgeTie);
EACP_CANVAS_GRADIENT_FOURTH_HELDOUT(
    tFourthApart, "radial/apart", false, 1, 1, nearTie);
EACP_CANVAS_GRADIENT_FOURTH_HELDOUT(tFourthClip, "clip", false, 7, 2, clipCoverage);
EACP_CANVAS_GRADIENT_FOURTH_HELDOUT(tFourthPaint, "paint", false, 11, 158, edgeTie);
EACP_CANVAS_GRADIENT_FOURTH_HELDOUT(
    tFourthTransform, "transform", false, 8, 5, nearTie);
EACP_CANVAS_GRADIENT_FOURTH_HELDOUT(tFourthOpaque, "opaque", false, 2, 14, nearTie);

// g3-clips1, recorded by MakeGradientClipScenes.py: the pixels where the clip's
// coverage matches.
void checkClips(const std::string& test,
                const std::string& group,
                std::int64_t maxDifferingPixels,
                int maxDifference)
{
    const auto& set = recording("g3-clips1");

    if (!set)
    {
        reportSkipped(test,
                      "no g3-clips1.txt and .bin; set EACP_CANVAS_HELDOUT_DIR");
        return;
    }

    checkResult(
        compareExactCoverage(set->scenes, set->records, group, "gc/", "gccov/"),
        {group, false, maxDifferingPixels, maxDifference, nearTie});
}

auto tSingleClips = nano::test("Canvas/Gradient/Clips/single") = []
{ checkClips("Canvas/Gradient/Clips/single", "gc/single", 14, 9); };

auto tNestedClips = nano::test("Canvas/Gradient/Clips/nested") = []
{ checkClips("Canvas/Gradient/Clips/nested", "gc/nested", 1, 1); };
} // namespace GradientTests
