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
    tHeldClip, "Canvas/HeldOut/clip", "held/clip", false, 24, 1);

const std::optional<HeldOutData>& glyphHeldOutData()
{
    static const auto data = []() -> std::optional<HeldOutData>
    {
        auto directory =
            dataDirectory("EACP_CANVAS_HELDOUT_DIR", EACP_CANVAS_HELDOUT_DIR);

        if (!directory)
            return std::nullopt;

        auto loaded = HeldOutData {readScenes(*directory / "gheldout2.txt"),
                                   readRecords(*directory / "gheldout2.bin")};

        if (loaded.scenes.empty() || loaded.records.empty())
            return std::nullopt;

        return loaded;
    }();

    return data;
}

void checkGlyphHeldOutGroup(const std::string& test, const Expectation& expectation)
{
    const auto& data = glyphHeldOutData();

    if (!data)
    {
        reportSkipped(
            test, "no gheldout2.txt and gheldout2.bin; set EACP_CANVAS_HELDOUT_DIR");
        return;
    }

    checkExpectation(data->scenes, data->records, expectation);
}

#define EACP_CANVAS_GLYPH_HELDOUT_TEST(registration, testName, ...)                 \
    auto registration = nano::test(testName) = []                                   \
    { checkGlyphHeldOutGroup(testName, Expectation {__VA_ARGS__}); }

constexpr auto heldHinted = "CoreText's grid fitting at this size not modelled";
constexpr auto heldUnhinted =
    "plain and smoothed: residue, and unexplained notches when smoothed";

EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldDejaVu9,
                               "Canvas/HeldOut/glyphsDejaVu9.6",
                               "ho/DejaVuSans.ttf/9.6",
                               false,
                               2567,
                               12,
                               heldUnhinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldDejaVu12,
                               "Canvas/HeldOut/glyphsDejaVu12.3",
                               "ho/DejaVuSans.ttf/12.3",
                               false,
                               3391,
                               28,
                               heldUnhinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldDejaVu15,
                               "Canvas/HeldOut/glyphsDejaVu15.7",
                               "ho/DejaVuSans.ttf/15.7",
                               false,
                               4052,
                               36,
                               heldUnhinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldDejaVu21,
                               "Canvas/HeldOut/glyphsDejaVu21.4",
                               "ho/DejaVuSans.ttf/21.4",
                               false,
                               5808,
                               46,
                               heldUnhinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldDejaVu26,
                               "Canvas/HeldOut/glyphsDejaVu26.9",
                               "ho/DejaVuSans.ttf/26.9",
                               false,
                               7339,
                               43,
                               heldUnhinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldDejaVu35,
                               "Canvas/HeldOut/glyphsDejaVu35.5",
                               "ho/DejaVuSans.ttf/35.5",
                               false,
                               6784,
                               45,
                               heldUnhinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldDejaVu45,
                               "Canvas/HeldOut/glyphsDejaVu45.3",
                               "ho/DejaVuSans.ttf/45.3",
                               false,
                               12219,
                               46,
                               heldUnhinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldDejaVu58,
                               "Canvas/HeldOut/glyphsDejaVu58",
                               "ho/DejaVuSans.ttf/58",
                               false,
                               11056,
                               44,
                               heldUnhinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldDejaVu72,
                               "Canvas/HeldOut/glyphsDejaVu72",
                               "ho/DejaVuSans.ttf/72",
                               false,
                               18783,
                               19,
                               heldUnhinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldDejaVuHinted8,
                               "Canvas/HeldOut/glyphsDejaVuHinted8",
                               "ho/DejaVuSans.ttf/8",
                               false,
                               12109,
                               130,
                               heldHinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldDejaVuHinted12,
                               "Canvas/HeldOut/glyphsDejaVuHinted12",
                               "ho/DejaVuSans.ttf/12",
                               false,
                               16299,
                               106,
                               heldHinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldDejaVuHinted15,
                               "Canvas/HeldOut/glyphsDejaVuHinted15",
                               "ho/DejaVuSans.ttf/15",
                               false,
                               20433,
                               153,
                               heldHinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldGeorgia9,
                               "Canvas/HeldOut/glyphsGeorgia9.6",
                               "ho/Georgia.ttf/9.6",
                               false,
                               2450,
                               12,
                               heldUnhinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldGeorgia15,
                               "Canvas/HeldOut/glyphsGeorgia15.7",
                               "ho/Georgia.ttf/15.7",
                               false,
                               3653,
                               32,
                               heldUnhinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldGeorgia26,
                               "Canvas/HeldOut/glyphsGeorgia26.9",
                               "ho/Georgia.ttf/26.9",
                               false,
                               5599,
                               46,
                               heldUnhinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldGeorgia45,
                               "Canvas/HeldOut/glyphsGeorgia45.3",
                               "ho/Georgia.ttf/45.3",
                               false,
                               10129,
                               46,
                               heldUnhinted);
EACP_CANVAS_GLYPH_HELDOUT_TEST(tHeldGeorgia72,
                               "Canvas/HeldOut/glyphsGeorgia72",
                               "ho/Georgia.ttf/72",
                               false,
                               13810,
                               23,
                               heldUnhinted);
} // namespace CanvasHeldOutTests
