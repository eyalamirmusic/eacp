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

constexpr auto longRamp = "cells of ramps over about 500 pixels long, one cell off "
                          "where t times the cell count is near a whole number";
constexpr auto nearTie = "the cell where t times the cell count lies within about "
                         "0.003 above a whole number";
constexpr auto edgeTie = "the same near ties at t = 0 and t = 1, which decide "
                         "whether a pixel is drawn";
constexpr auto clipCoverage = "path clip coverage, as in the colour groups, and "
                              "near ties";

EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeBlackWhite, "blackWhite", 1, "", 174, 1, longRamp);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeLong, "long", 2, "", 5720, 1, longRamp);
EACP_CANVAS_GRADIENT_EXACT(tProbeLevels, "levels", 3, "");
EACP_CANVAS_GRADIENT_BOUNDED(tProbeRows, "rowPhase", 4, "", 256, 1, longRamp);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeOptions, "options", 5, "", 8, 255, edgeTie);
EACP_CANVAS_GRADIENT_EXACT(tProbeAngles, "angles", 6, "");
EACP_CANVAS_GRADIENT_BOUNDED(tProbeClipped, "clippedPhase", 7, "", 329, 1, longRamp);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeLengths, "lengths", 8, "", 304, 1, longRamp);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeDiagonal, "diagonal", 9, "diag", 3, 255, edgeTie);
EACP_CANVAS_GRADIENT_EXACT(tProbeEnd, "end", 9, "end");
EACP_CANVAS_GRADIENT_EXACT(tProbeReverse, "reverse", 9, "rev");
EACP_CANVAS_GRADIENT_EXACT(tProbeStops, "stops", 9, "stops");
EACP_CANVAS_GRADIENT_EXACT(tProbeAlpha, "alpha", 9, "alpha");
EACP_CANVAS_GRADIENT_EXACT(tProbeOver, "over", 9, "over");
EACP_CANVAS_GRADIENT_BOUNDED(tProbeTransform, "transform", 9, "ctm", 3, 6, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeClip, "clip", 9, "clip", 5, 4, clipCoverage);
EACP_CANVAS_GRADIENT_EXACT(tProbeGlobalAlpha, "globalAlpha", 10, "");
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeDirections, "directions", 11, "", 316, 6, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeRadial, "radialCases", 12, "", 350, 9, nearTie);
EACP_CANVAS_GRADIENT_EXACT(tProbeConcentric, "radialConcentric", 13, "conc");
EACP_CANVAS_GRADIENT_EXACT(tProbeRing, "radialRing", 13, "ring");
EACP_CANVAS_GRADIENT_EXACT(tProbeFocal, "radialFocal", 13, "focal");
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeVertical, "mixedVertical", 14, "vert", 5, 6, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeMixedConcentric, "mixedConcentric", 14, "conc", 18, 9, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeMixedRadial, "mixedRadial", 14, "rad", 5, 9, nearTie);
EACP_CANVAS_GRADIENT_EXACT(tProbeMixedLinear, "mixedLinear", 14, "lin");
EACP_CANVAS_GRADIENT_EXACT(tProbeMixedStops, "mixedStops", 14, "stops");
EACP_CANVAS_GRADIENT_EXACT(tProbeMixedAlpha, "mixedAlpha", 14, "alpha");
EACP_CANVAS_GRADIENT_EXACT(tProbeMixedCopy, "mixedCopy", 14, "copy");
EACP_CANVAS_GRADIENT_EXACT(tProbeMixedClear, "mixedClear", 14, "clear");
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeOpaque, "mixedOpaque", 14, "opaque", 12, 204, edgeTie);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeSize, "mixedSize", 14, "size", 16, 4, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeSizeRadial, "mixedSizeRadial", 14, "sizerad", 7, 8, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(tProbeSplit, "mixedSplit", 14, "split", 10, 3, nearTie);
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
    tProbeLinearBounds, "linearBounds", 16, "lanchor", 103, 255, edgeTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeLinearLength, "linearLength", 16, "llen", 12, 255, edgeTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeRadialLength, "radialLength", 16, "rlen", 47, 9, nearTie);
EACP_CANVAS_GRADIENT_EXACT(tProbeOneLocation, "oneLocation", 16, "same");
EACP_CANVAS_GRADIENT_EXACT(tProbeOneLocationRadial,
                           "oneLocationRadial",
                           16,
                           "samerad");
EACP_CANVAS_GRADIENT_EXACT(tProbeOneLocationThree, "oneLocationThree", 16, "same3");
EACP_CANVAS_GRADIENT_BOUNDED(tProbeCopyBand, "copyBand", 16, "copy", 6, 6, nearTie);
EACP_CANVAS_GRADIENT_BOUNDED(
    tProbeOffCentre, "offCentre", 16, "offcentre", 132, 5, nearTie);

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

// g2-heldout1, recorded by MakeGradientScenes.py after the rules of 7eed140d;
// the rules were refitted afterwards, so it is a fitting set now.
#define EACP_CANVAS_GRADIENT_FIRST_HELDOUT(registration, name, ...)                 \
    auto registration = nano::test("Canvas/Gradient/HeldOut1/" name) = []           \
    {                                                                               \
        checkRecorded("Canvas/Gradient/HeldOut1/" name,                             \
                      "g2-heldout1",                                                \
                      Expectation {"hg/" name, false, __VA_ARGS__});                \
    }

constexpr auto nestedOrigin = "the dither origin of an unextended gradient "
                              "between nested circles off centre, and near ties";

EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstAxis, "linear/axis", 183, 8, nearTie);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstOblique, "linear/oblique", 98, 27, nearTie);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstStops, "stops", 53, 13, nearTie);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(
    tFirstCentred, "radial/centred", 145, 31, nearTie);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(
    tFirstInside, "radial/inside", 1538, 31, nestedOrigin);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstApart, "radial/apart", 72, 9, nearTie);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstClip, "clip", 291, 5, clipCoverage);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstPaint, "paint", 38, 5, nearTie);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstTransform, "transform", 111, 18, nearTie);
EACP_CANVAS_GRADIENT_FIRST_HELDOUT(tFirstOpaque, "opaque", 58, 26, nearTie);

// g2-heldout2, recorded by MakeGradientScenes.py after the rules of 24141779.
#define EACP_CANVAS_GRADIENT_HELDOUT(registration, name, ...)                       \
    auto registration = nano::test("Canvas/Gradient/HeldOut2/" name) = []           \
    {                                                                               \
        checkRecorded("Canvas/Gradient/HeldOut2/" name,                             \
                      "g2-heldout2",                                                \
                      Expectation {"hg/" name, __VA_ARGS__});                       \
    }

constexpr auto apartOrigin = "two unextended gradients between circles apart, "
                             "not explained, and near ties";
constexpr auto rotatedPoint = "a gradient from a point at the centre of its end "
                              "circle under a rotation, nested circles off "
                              "centre, and near ties";

EACP_CANVAS_GRADIENT_HELDOUT(tHeldAxis, "linear/axis");
EACP_CANVAS_GRADIENT_HELDOUT(tHeldOblique, "linear/oblique", false, 94, 36, nearTie);
EACP_CANVAS_GRADIENT_HELDOUT(tHeldStops, "stops", false, 35, 50, nearTie);
EACP_CANVAS_GRADIENT_HELDOUT(
    tHeldCentred, "radial/centred", false, 153, 255, edgeTie);
EACP_CANVAS_GRADIENT_HELDOUT(
    tHeldInside, "radial/inside", false, 2707, 58, nestedOrigin);
EACP_CANVAS_GRADIENT_HELDOUT(tHeldApart, "radial/apart", false, 279, 8, apartOrigin);
EACP_CANVAS_GRADIENT_HELDOUT(tHeldClip, "clip", false, 12, 25, clipCoverage);
EACP_CANVAS_GRADIENT_HELDOUT(tHeldPaint, "paint", false, 143, 9, nearTie);
EACP_CANVAS_GRADIENT_HELDOUT(
    tHeldTransform, "transform", false, 3939, 20, rotatedPoint);
EACP_CANVAS_GRADIENT_HELDOUT(tHeldOpaque, "opaque", false, 383, 59, nestedOrigin);
} // namespace GradientTests
