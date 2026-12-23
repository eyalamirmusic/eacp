#include "Common.h"

using namespace CanvasTesting;

namespace CanvasColorTests
{
using nano::check;

auto tPremultiplyRounds = nano::test("Canvas/Color/premultiplyRoundsInFloats") = []
{
    check(premultiply(1.0, 0.5, 0.0, 0.5) == Rgba8 {128, 64, 0, 128});
    check(premultiply(2.0, -1.0, 1.0, 1.5) == Rgba8 {255, 0, 255, 255});
    check(premultiply(0.00196078431272549, 0.0, 0.0, 1.0).r == 1);
    check(premultiply(1.0, 1.0, 1.0, 0.0) == Rgba8 {});
};

auto tBlendFormulas = nano::test("Canvas/Color/blendFormulas") = []
{
    auto destination = Rgba8 {10, 86, 6, 86};
    auto opaque = Rgba8 {136, 205, 244, 255};
    auto translucent = Rgba8 {100, 17, 128, 128};

    check(blend(destination, opaque, 42, BlendMode::normal)
          == Rgba8 {30, 105, 45, 113});
    check(blend(destination, translucent, 255, BlendMode::normal)
          == Rgba8 {105, 60, 131, 171});
    check(blend(Rgba8 {1, 1, 1, 1}, Rgba8 {0, 0, 0, 255}, 1, BlendMode::copy)
          == Rgba8 {1, 1, 1, 1});
    check(blend(Rgba8 {100, 100, 100, 100}, translucent, 1, BlendMode::clear)
          == Rgba8 {100, 100, 100, 100});

    for (auto mode: {BlendMode::normal, BlendMode::copy, BlendMode::clear})
        check(blend(destination, translucent, 0, mode) == destination);
};

auto tSaveRestoresColour = nano::test("Canvas/Color/saveRestoresFillState") = []
{
    auto canvas = ColorCanvas {2, 1};
    canvas.setFillColor(1.0, 0.0, 0.0);
    canvas.save();
    canvas.setFillColor(0.0, 0.0, 1.0);
    canvas.setAlpha(0.5);
    canvas.restore();
    canvas.fillRect({0, 0, 1, 1});

    check(canvas.getBitmap().at(0, 0) == Rgba8 {255, 0, 0, 255});
    check(canvas.getBitmap().at(1, 0) == Rgba8 {});
};

struct SceneSet
{
    Vector<Scene> scenes;
    Records records;
};

std::optional<SceneSet> loadSet(std::string_view variable,
                                std::string_view configured,
                                const std::string& scenesFile,
                                const std::string& recordsFile)
{
    auto directory = dataDirectory(variable, configured);

    if (!directory)
        return std::nullopt;

    auto loaded = SceneSet {readScenes(*directory / scenesFile),
                            readRecords(*directory / recordsFile)};

    if (loaded.scenes.empty() || loaded.records.empty())
        return std::nullopt;

    return loaded;
}

const std::optional<SceneSet>& referenceSet()
{
    static const auto data = loadSet("EACP_CANVAS_REFERENCE_DIR",
                                     EACP_CANVAS_REFERENCE_DIR,
                                     "scenes.txt",
                                     "reference.bin");
    return data;
}

const std::optional<SceneSet>& fittedSet()
{
    static const auto data = loadSet("EACP_CANVAS_HELDOUT_DIR",
                                     EACP_CANVAS_HELDOUT_DIR,
                                     "c-fitted2.txt",
                                     "c-fitted2.bin");
    return data;
}

const std::optional<SceneSet>& heldOutSet()
{
    static const auto data = loadSet("EACP_CANVAS_HELDOUT_DIR",
                                     EACP_CANVAS_HELDOUT_DIR,
                                     "c-heldout2.txt",
                                     "c-heldout2.bin");
    return data;
}

void checkGroup(const std::optional<SceneSet>& data,
                const std::string& test,
                const std::string& missing,
                const Expectation& expectation)
{
    if (!data)
    {
        reportSkipped(test, missing);
        return;
    }

    checkExpectation(data->scenes, data->records, expectation);
}

constexpr auto noReference =
    "no scenes.txt and reference.bin; set EACP_CANVAS_REFERENCE_DIR";
constexpr auto noFitted =
    "no c-fitted2.txt and c-fitted2.bin; set EACP_CANVAS_HELDOUT_DIR";
constexpr auto noHeldOut =
    "no c-heldout2.txt and c-heldout2.bin; set EACP_CANVAS_HELDOUT_DIR";

#define EACP_CANVAS_COLOR_REFERENCE_TEST(registration, testName, ...)               \
    auto registration = nano::test(testName) = []                                   \
    {                                                                               \
        checkGroup(                                                                 \
            referenceSet(), testName, noReference, Expectation {__VA_ARGS__});      \
    }

#define EACP_CANVAS_COLOR_FITTED_TEST(registration, testName, ...)                  \
    auto registration = nano::test(testName) = []                                   \
    { checkGroup(fittedSet(), testName, noFitted, Expectation {__VA_ARGS__}); }

#define EACP_CANVAS_COLOR_HELDOUT_TEST(registration, testName, ...)                 \
    auto registration = nano::test(testName) = []                                   \
    { checkGroup(heldOutSet(), testName, noHeldOut, Expectation {__VA_ARGS__}); }

// The pixels of a held-out group whose coverage eacp-canvas matches: the colour
// arithmetic alone.
#define EACP_CANVAS_COLOR_EXACT_COVERAGE_TEST(registration, testName, group)        \
    auto registration = nano::test(testName) = []                                   \
    {                                                                               \
        const auto& data = heldOutSet();                                            \
        if (!data)                                                                  \
        {                                                                           \
            reportSkipped(testName, noHeldOut);                                     \
            return;                                                                 \
        }                                                                           \
        checkResult(compareExactCoverage(                                           \
                        data->scenes, data->records, group, "hc/", "hcov/"),        \
                    Expectation {group, true, 0, 0, "pixels of exact coverage"});   \
    }

EACP_CANVAS_COLOR_REFERENCE_TEST(tBlendNormalOpaque,
                                 "Canvas/Color/Reference/normalOpaque",
                                 "blend/opaque/0");
EACP_CANVAS_COLOR_REFERENCE_TEST(tBlendNormalTranslucent,
                                 "Canvas/Color/Reference/normalTranslucent",
                                 "blend/translucent/0");
EACP_CANVAS_COLOR_REFERENCE_TEST(tBlendClearOpaque,
                                 "Canvas/Color/Reference/clearOpaque",
                                 "blend/opaque/16");
EACP_CANVAS_COLOR_REFERENCE_TEST(tBlendClearTranslucent,
                                 "Canvas/Color/Reference/clearTranslucent",
                                 "blend/translucent/16");
EACP_CANVAS_COLOR_REFERENCE_TEST(tBlendCopyOpaque,
                                 "Canvas/Color/Reference/copyOpaque",
                                 "blend/opaque/17");
EACP_CANVAS_COLOR_REFERENCE_TEST(tBlendCopyTranslucent,
                                 "Canvas/Color/Reference/copyTranslucent",
                                 "blend/translucent/17");
EACP_CANVAS_COLOR_REFERENCE_TEST(tBlendReadback,
                                 "Canvas/Color/Reference/readback",
                                 "blend/readback");
EACP_CANVAS_COLOR_REFERENCE_TEST(tBlendCoverage,
                                 "Canvas/Color/Reference/coverage",
                                 "blend/coverage");

constexpr auto boxResidue = "the box route's coverage on a few pixels";
constexpr auto generalResidue = "the general route's coverage";
constexpr auto glyphResidue = "glyph coverage, as in the alpha glyph groups";

EACP_CANVAS_COLOR_FITTED_TEST(tFittedConvert,
                              "Canvas/Color/Fitted/convert",
                              "color/convert");
EACP_CANVAS_COLOR_FITTED_TEST(tFittedOver, "Canvas/Color/Fitted/over", "color/over");
EACP_CANVAS_COLOR_FITTED_TEST(tFittedCoverageFillRect,
                              "Canvas/Color/Fitted/coverageFillRect",
                              "color/coverage/fillrect");
EACP_CANVAS_COLOR_FITTED_TEST(tFittedCoverageBox,
                              "Canvas/Color/Fitted/coverageBox",
                              "color/coverage/box",
                              false,
                              7,
                              1,
                              boxResidue);
EACP_CANVAS_COLOR_FITTED_TEST(tFittedCoverageTriangle,
                              "Canvas/Color/Fitted/coverageTriangle",
                              "color/coverage/triangle",
                              false,
                              3,
                              1,
                              generalResidue);
EACP_CANVAS_COLOR_FITTED_TEST(tFittedCopy, "Canvas/Color/Fitted/copy", "color/copy");
EACP_CANVAS_COLOR_FITTED_TEST(tFittedClear,
                              "Canvas/Color/Fitted/clear",
                              "color/clear");
EACP_CANVAS_COLOR_FITTED_TEST(tFittedGlobalAlphaFillRect,
                              "Canvas/Color/Fitted/globalAlphaFillRect",
                              "color/globalAlpha/fillrect");
EACP_CANVAS_COLOR_FITTED_TEST(tFittedGlobalAlphaBox,
                              "Canvas/Color/Fitted/globalAlphaBox",
                              "color/globalAlpha/box",
                              false,
                              3,
                              1,
                              boxResidue);
EACP_CANVAS_COLOR_FITTED_TEST(tFittedClipRectFillRect,
                              "Canvas/Color/Fitted/clipRectFillRect",
                              "color/clip/rect/fillrect");
EACP_CANVAS_COLOR_FITTED_TEST(tFittedClipRectBox,
                              "Canvas/Color/Fitted/clipRectBox",
                              "color/clip/rect/box",
                              false,
                              2,
                              1,
                              boxResidue);
EACP_CANVAS_COLOR_FITTED_TEST(tFittedClipEllipse,
                              "Canvas/Color/Fitted/clipEllipse",
                              "color/clip/ellipse",
                              false,
                              4,
                              1,
                              generalResidue);
EACP_CANVAS_COLOR_FITTED_TEST(tFittedSpan, "Canvas/Color/Fitted/span", "color/span");
EACP_CANVAS_COLOR_FITTED_TEST(tFittedFresh,
                              "Canvas/Color/Fitted/fresh",
                              "color/fresh");
EACP_CANVAS_COLOR_FITTED_TEST(tFittedGlyphs,
                              "Canvas/Color/Fitted/glyphs",
                              "color/glyphs",
                              false,
                              2450,
                              42,
                              glyphResidue);

EACP_CANVAS_COLOR_HELDOUT_TEST(
    tHeldBoxes, "Canvas/Color/HeldOut/boxes", "hc/boxes", false, 4, 1, boxResidue);
EACP_CANVAS_COLOR_HELDOUT_TEST(tHeldBoxesClipped,
                               "Canvas/Color/HeldOut/boxesClipped",
                               "hc/boxes/clipped",
                               false,
                               1,
                               1,
                               boxResidue);
EACP_CANVAS_COLOR_HELDOUT_TEST(tHeldTriangles,
                               "Canvas/Color/HeldOut/triangles",
                               "hc/triangles",
                               false,
                               50,
                               2,
                               generalResidue);
EACP_CANVAS_COLOR_HELDOUT_TEST(tHeldTrianglesClipped,
                               "Canvas/Color/HeldOut/trianglesClipped",
                               "hc/triangles/clipped",
                               false,
                               37,
                               2,
                               generalResidue);
EACP_CANVAS_COLOR_HELDOUT_TEST(tHeldCurves,
                               "Canvas/Color/HeldOut/curves",
                               "hc/curves",
                               false,
                               160,
                               2,
                               generalResidue);
EACP_CANVAS_COLOR_HELDOUT_TEST(tHeldCurvesClipped,
                               "Canvas/Color/HeldOut/curvesClipped",
                               "hc/curves/clipped",
                               false,
                               19,
                               2,
                               generalResidue);
EACP_CANVAS_COLOR_HELDOUT_TEST(tHeldGlyphs,
                               "Canvas/Color/HeldOut/glyphs",
                               "hc/glyphs",
                               false,
                               597,
                               10,
                               glyphResidue);
EACP_CANVAS_COLOR_HELDOUT_TEST(tHeldGlyphsClipped,
                               "Canvas/Color/HeldOut/glyphsClipped",
                               "hc/glyphs/clipped",
                               false,
                               28,
                               1,
                               glyphResidue);
EACP_CANVAS_COLOR_HELDOUT_TEST(tHeldMixed,
                               "Canvas/Color/HeldOut/mixed",
                               "hc/mixed",
                               false,
                               139,
                               25,
                               glyphResidue);
EACP_CANVAS_COLOR_HELDOUT_TEST(tHeldMixedClipped,
                               "Canvas/Color/HeldOut/mixedClipped",
                               "hc/mixed/clipped",
                               false,
                               10,
                               1,
                               glyphResidue);

EACP_CANVAS_COLOR_EXACT_COVERAGE_TEST(tHeldBoxesExact,
                                      "Canvas/Color/HeldOut/boxesExactCoverage",
                                      "hc/boxes");
EACP_CANVAS_COLOR_EXACT_COVERAGE_TEST(tHeldTrianglesExact,
                                      "Canvas/Color/HeldOut/trianglesExactCoverage",
                                      "hc/triangles");
EACP_CANVAS_COLOR_EXACT_COVERAGE_TEST(tHeldCurvesExact,
                                      "Canvas/Color/HeldOut/curvesExactCoverage",
                                      "hc/curves");
EACP_CANVAS_COLOR_EXACT_COVERAGE_TEST(tHeldGlyphsExact,
                                      "Canvas/Color/HeldOut/glyphsExactCoverage",
                                      "hc/glyphs");
EACP_CANVAS_COLOR_EXACT_COVERAGE_TEST(tHeldMixedExact,
                                      "Canvas/Color/HeldOut/mixedExactCoverage",
                                      "hc/mixed");
} // namespace CanvasColorTests
