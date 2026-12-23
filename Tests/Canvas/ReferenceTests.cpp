#include "Common.h"

using namespace CanvasTesting;

namespace CanvasReferenceTests
{
struct ReferenceData
{
    Vector<Scene> scenes;
    Records records;
};

const std::optional<ReferenceData>& referenceData()
{
    static const auto data = []() -> std::optional<ReferenceData>
    {
        auto directory =
            dataDirectory("EACP_CANVAS_REFERENCE_DIR", EACP_CANVAS_REFERENCE_DIR);

        if (!directory)
            return std::nullopt;

        auto loaded = ReferenceData {readScenes(*directory / "scenes.txt"),
                                     readRecords(*directory / "reference.bin")};

        if (loaded.scenes.empty() || loaded.records.empty())
            return std::nullopt;

        return loaded;
    }();

    return data;
}

void checkReferenceGroup(const std::string& test, const Expectation& expectation)
{
    const auto& data = referenceData();

    if (!data)
    {
        reportSkipped(
            test, "no scenes.txt and reference.bin; set EACP_CANVAS_REFERENCE_DIR");
        return;
    }

    checkExpectation(data->scenes, data->records, expectation);
}

#define EACP_CANVAS_REFERENCE_TEST(registration, testName, ...)                     \
    auto registration = nano::test(testName) = []                                   \
    { checkReferenceGroup(testName, Expectation {__VA_ARGS__}); }

EACP_CANVAS_REFERENCE_TEST(tEdgeVertical,
                           "Canvas/Reference/edgeVertical",
                           "edge/vertical");
EACP_CANVAS_REFERENCE_TEST(tEdgeHorizontal,
                           "Canvas/Reference/edgeHorizontal",
                           "edge/horizontal");
EACP_CANVAS_REFERENCE_TEST(tEdgeVerticalPath,
                           "Canvas/Reference/edgeVerticalPath",
                           "edge/verticalPath",
                           false,
                           2,
                           254);
EACP_CANVAS_REFERENCE_TEST(tEdgeCorner,
                           "Canvas/Reference/edgeCorner",
                           "edge/corner");
EACP_CANVAS_REFERENCE_TEST(tSlope, "Canvas/Reference/slope", "slope", false, 4, 1);
EACP_CANVAS_REFERENCE_TEST(
    tTriangle, "Canvas/Reference/triangle", "triangle", false, 15, 1);
EACP_CANVAS_REFERENCE_TEST(
    tPolygonFill, "Canvas/Reference/polygonFill", "polygon/fill", false, 46, 1);
EACP_CANVAS_REFERENCE_TEST(tPolygonEvenOdd,
                           "Canvas/Reference/polygonEvenOdd",
                           "polygon/eofill",
                           false,
                           50,
                           1);
EACP_CANVAS_REFERENCE_TEST(tSharedPixel,
                           "Canvas/Reference/sharedPixel",
                           "sharedPixel");
EACP_CANVAS_REFERENCE_TEST(tCoincident, "Canvas/Reference/coincident", "coincident");
EACP_CANVAS_REFERENCE_TEST(tSliver, "Canvas/Reference/sliver", "sliver");
EACP_CANVAS_REFERENCE_TEST(
    tCircle, "Canvas/Reference/circle", "circle", false, 2, 1);
EACP_CANVAS_REFERENCE_TEST(tCurve, "Canvas/Reference/curve", "curve", false, 11, 1);
EACP_CANVAS_REFERENCE_TEST(tClip, "Canvas/Reference/clip", "clip");

constexpr auto hinted = "CoreText's grid fitting at this size not modelled";
constexpr auto unhinted = "glyph rasterizer residue";
constexpr auto smoothed = "residue and unexplained single-pixel notches at curve "
                          "extremes";

EACP_CANVAS_REFERENCE_TEST(tGlyphs7Plain,
                           "Canvas/Reference/glyphs7Plain",
                           "glyphs/7/plain",
                           false,
                           705,
                           17,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs7Smooth0,
                           "Canvas/Reference/glyphs7Smooth0",
                           "glyphs/7/smooth/0",
                           false,
                           126,
                           1,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs7Smooth1,
                           "Canvas/Reference/glyphs7Smooth1",
                           "glyphs/7/smooth/1",
                           false,
                           684,
                           8,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs7Smooth2,
                           "Canvas/Reference/glyphs7Smooth2",
                           "glyphs/7/smooth/2",
                           false,
                           1012,
                           29,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs10Plain,
                           "Canvas/Reference/glyphs10Plain",
                           "glyphs/10/plain",
                           false,
                           1788,
                           191,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs10Smooth0,
                           "Canvas/Reference/glyphs10Smooth0",
                           "glyphs/10/smooth/0",
                           false,
                           1540,
                           113,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs10Smooth1,
                           "Canvas/Reference/glyphs10Smooth1",
                           "glyphs/10/smooth/1",
                           false,
                           1524,
                           100,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs10Smooth2,
                           "Canvas/Reference/glyphs10Smooth2",
                           "glyphs/10/smooth/2",
                           false,
                           1414,
                           65,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs13Plain,
                           "Canvas/Reference/glyphs13Plain",
                           "glyphs/13/plain",
                           false,
                           2603,
                           210,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs13Smooth0,
                           "Canvas/Reference/glyphs13Smooth0",
                           "glyphs/13/smooth/0",
                           false,
                           2648,
                           186,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs13Smooth1,
                           "Canvas/Reference/glyphs13Smooth1",
                           "glyphs/13/smooth/1",
                           false,
                           2603,
                           172,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs13Smooth2,
                           "Canvas/Reference/glyphs13Smooth2",
                           "glyphs/13/smooth/2",
                           false,
                           2248,
                           119,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs17Plain,
                           "Canvas/Reference/glyphs17Plain",
                           "glyphs/17/plain",
                           false,
                           3457,
                           156,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs17Smooth0,
                           "Canvas/Reference/glyphs17Smooth0",
                           "glyphs/17/smooth/0",
                           false,
                           3308,
                           105,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs17Smooth1,
                           "Canvas/Reference/glyphs17Smooth1",
                           "glyphs/17/smooth/1",
                           false,
                           3201,
                           84,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs17Smooth2,
                           "Canvas/Reference/glyphs17Smooth2",
                           "glyphs/17/smooth/2",
                           false,
                           2710,
                           38,
                           hinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs24Plain,
                           "Canvas/Reference/glyphs24Plain",
                           "glyphs/24/plain",
                           false,
                           466,
                           1,
                           unhinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs24Smooth0,
                           "Canvas/Reference/glyphs24Smooth0",
                           "glyphs/24/smooth/0",
                           false,
                           420,
                           5,
                           smoothed);
EACP_CANVAS_REFERENCE_TEST(tGlyphs24Smooth1,
                           "Canvas/Reference/glyphs24Smooth1",
                           "glyphs/24/smooth/1",
                           false,
                           430,
                           10,
                           smoothed);
EACP_CANVAS_REFERENCE_TEST(tGlyphs24Smooth2,
                           "Canvas/Reference/glyphs24Smooth2",
                           "glyphs/24/smooth/2",
                           false,
                           448,
                           23,
                           smoothed);
EACP_CANVAS_REFERENCE_TEST(tGlyphs32Plain,
                           "Canvas/Reference/glyphs32Plain",
                           "glyphs/32/plain",
                           false,
                           130,
                           1,
                           unhinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs32Smooth0,
                           "Canvas/Reference/glyphs32Smooth0",
                           "glyphs/32/smooth/0",
                           false,
                           156,
                           16,
                           smoothed);
EACP_CANVAS_REFERENCE_TEST(tGlyphs32Smooth1,
                           "Canvas/Reference/glyphs32Smooth1",
                           "glyphs/32/smooth/1",
                           false,
                           138,
                           20,
                           smoothed);
EACP_CANVAS_REFERENCE_TEST(tGlyphs32Smooth2,
                           "Canvas/Reference/glyphs32Smooth2",
                           "glyphs/32/smooth/2",
                           false,
                           147,
                           28,
                           smoothed);
EACP_CANVAS_REFERENCE_TEST(tGlyphs40Plain,
                           "Canvas/Reference/glyphs40Plain",
                           "glyphs/40/plain",
                           false,
                           147,
                           1,
                           unhinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs40Smooth0,
                           "Canvas/Reference/glyphs40Smooth0",
                           "glyphs/40/smooth/0",
                           false,
                           208,
                           27,
                           smoothed);
EACP_CANVAS_REFERENCE_TEST(tGlyphs40Smooth1,
                           "Canvas/Reference/glyphs40Smooth1",
                           "glyphs/40/smooth/1",
                           false,
                           169,
                           45,
                           smoothed);
EACP_CANVAS_REFERENCE_TEST(tGlyphs40Smooth2,
                           "Canvas/Reference/glyphs40Smooth2",
                           "glyphs/40/smooth/2",
                           false,
                           169,
                           45,
                           smoothed);
EACP_CANVAS_REFERENCE_TEST(tGlyphs64Plain,
                           "Canvas/Reference/glyphs64Plain",
                           "glyphs/64/plain",
                           false,
                           316,
                           2,
                           unhinted);
EACP_CANVAS_REFERENCE_TEST(tGlyphs64Smooth0,
                           "Canvas/Reference/glyphs64Smooth0",
                           "glyphs/64/smooth/0",
                           false,
                           280,
                           47,
                           smoothed);
EACP_CANVAS_REFERENCE_TEST(tGlyphs64Smooth1,
                           "Canvas/Reference/glyphs64Smooth1",
                           "glyphs/64/smooth/1",
                           false,
                           280,
                           47,
                           smoothed);
EACP_CANVAS_REFERENCE_TEST(tGlyphs64Smooth2,
                           "Canvas/Reference/glyphs64Smooth2",
                           "glyphs/64/smooth/2",
                           false,
                           280,
                           47,
                           smoothed);
} // namespace CanvasReferenceTests
