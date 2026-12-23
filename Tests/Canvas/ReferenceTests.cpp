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
} // namespace CanvasReferenceTests
