#include "Common.h"

using namespace CanvasTesting;

namespace CanvasHeldOutTests
{
struct HeldOutData
{
    Vector<Scene> scenes;
    Records records;
};

const std::optional<HeldOutData>& heldOutData()
{
    static const auto data = []() -> std::optional<HeldOutData>
    {
        auto directory =
            dataDirectory("EACP_CANVAS_HELDOUT_DIR", EACP_CANVAS_HELDOUT_DIR);

        if (!directory)
            return std::nullopt;

        auto loaded = HeldOutData {readScenes(*directory / "heldout2.txt"),
                                   readRecords(*directory / "heldout2.bin")};

        if (loaded.scenes.empty() || loaded.records.empty())
            return std::nullopt;

        return loaded;
    }();

    return data;
}

void checkHeldOutGroup(const std::string& test, const Expectation& expectation)
{
    const auto& data = heldOutData();

    if (!data)
    {
        reportSkipped(
            test, "no heldout2.txt and heldout2.bin; set EACP_CANVAS_HELDOUT_DIR");
        return;
    }

    checkExpectation(data->scenes, data->records, expectation);
}

#define EACP_CANVAS_HELDOUT_TEST(registration, testName, ...)                       \
    auto registration = nano::test(testName) = []                                   \
    { checkHeldOutGroup(testName, Expectation {__VA_ARGS__}); }

EACP_CANVAS_HELDOUT_TEST(
    tHeldTriangle, "Canvas/HeldOut/triangle", "held/triangle", false, 66, 1);
EACP_CANVAS_HELDOUT_TEST(tHeldPolygonFill,
                         "Canvas/HeldOut/polygonFill",
                         "held/polygon/fill",
                         false,
                         229,
                         1);
EACP_CANVAS_HELDOUT_TEST(tHeldPolygonEvenOdd,
                         "Canvas/HeldOut/polygonEvenOdd",
                         "held/polygon/eofill",
                         false,
                         244,
                         1);
EACP_CANVAS_HELDOUT_TEST(
    tHeldMixed, "Canvas/HeldOut/mixed", "held/mixed", false, 1013, 3);
EACP_CANVAS_HELDOUT_TEST(
    tHeldEllipse, "Canvas/HeldOut/ellipse", "held/ellipse", false, 32, 1);
EACP_CANVAS_HELDOUT_TEST(tHeldRoundedRect,
                         "Canvas/HeldOut/roundedRect",
                         "held/roundedRect",
                         false,
                         12,
                         1);
EACP_CANVAS_HELDOUT_TEST(tHeldRect, "Canvas/HeldOut/rect", "held/rect");
EACP_CANVAS_HELDOUT_TEST(tHeldFillRect, "Canvas/HeldOut/fillRect", "held/fillRect");
EACP_CANVAS_HELDOUT_TEST(
    tHeldLarge, "Canvas/HeldOut/large", "held/large", false, 258, 4);
EACP_CANVAS_HELDOUT_TEST(
    tHeldOutside, "Canvas/HeldOut/outside", "held/outside", false, 60, 2);
EACP_CANVAS_HELDOUT_TEST(
    tHeldClip, "Canvas/HeldOut/clip", "held/clip", false, 47, 2);
} // namespace CanvasHeldOutTests
