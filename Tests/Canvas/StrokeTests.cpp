#include "Common.h"

#include <map>

using namespace CanvasTesting;

namespace CanvasStrokeTests
{
struct StrokeData
{
    Vector<Scene> scenes;
    Records records;
};

struct StrokeDataSet
{
    std::string variable;
    std::string fallback;
    std::string scenes;
    std::string records;
};

const StrokeDataSet referenceSet {"EACP_CANVAS_REFERENCE_DIR",
                                  EACP_CANVAS_REFERENCE_DIR,
                                  "scenes.txt",
                                  "reference.bin"};

StrokeDataSet strokeSet(const std::string& name)
{
    return {"EACP_CANVAS_HELDOUT_DIR",
            EACP_CANVAS_HELDOUT_DIR,
            name + ".txt",
            name + ".bin"};
}

const std::optional<StrokeData>& strokeData(const StrokeDataSet& set)
{
    static auto cache = std::map<std::string, std::optional<StrokeData>> {};
    auto key = set.variable + "/" + set.scenes;
    auto found = cache.find(key);

    if (found != cache.end())
        return found->second;

    auto& data = cache[key];
    auto directory = dataDirectory(set.variable, set.fallback.c_str());

    if (!directory)
        return data;

    auto loaded = StrokeData {readScenes(*directory / set.scenes),
                              readRecords(*directory / set.records)};

    if (!loaded.scenes.empty() && !loaded.records.empty())
        data = std::move(loaded);

    return data;
}

bool loadedOrSkipped(const std::string& test, const StrokeDataSet& set)
{
    if (strokeData(set))
        return true;

    reportSkipped(
        test,
        Strings::format(
            "no {} and {}; set {}", set.scenes, set.records, set.variable));
    return false;
}

void checkStrokeGroup(const std::string& test,
                      const StrokeDataSet& set,
                      const Expectation& expectation)
{
    if (loadedOrSkipped(test, set))
        checkExpectation(
            strokeData(set)->scenes, strokeData(set)->records, expectation);
}

struct OutlineExpectation
{
    std::string group;
    bool exact = true;
    int minimumSame = 0;
    double maxDistance = 0.0;
    std::string why = {};
};

struct OutlineGroupResult
{
    int outlines = 0;
    int same = 0;
    int missing = 0;
    double largestDistance = 0.0;
};

OutlineGroupResult compareOutlineGroup(const StrokeData& data,
                                       const std::string& group)
{
    auto result = OutlineGroupResult {};

    for (const auto& scene: data.scenes)
        forEachOutline(
            scene,
            [&](const std::string& name, const Path& ours)
            {
                if (!isInGroup(name, group))
                    return;

                auto found = data.records.find(name);

                if (found == data.records.end() || found->second.width != 0)
                {
                    ++result.missing;
                    return;
                }

                auto comparison =
                    compareOutlines(ours, parsePath(found->second.bytes));
                ++result.outlines;
                result.same += comparison.sameElements ? 1 : 0;
                result.largestDistance =
                    std::max(result.largestDistance, comparison.largestDistance);
            });

    return result;
}

void checkOutlineGroup(const std::string& test,
                       const StrokeDataSet& set,
                       const OutlineExpectation& expectation)
{
    if (!loadedOrSkipped(test, set))
        return;

    auto result = compareOutlineGroup(*strokeData(set), expectation.group);
    auto label = std::string {expectation.exact ? "exact" : "approximate"};

    if (!expectation.why.empty())
        label += ", " + expectation.why;

    Console::print(Strings::format(
        "[{}] {}: {} outlines, {} the same, largest distance {:.3g} px",
        label,
        expectation.group,
        result.outlines,
        result.same,
        result.largestDistance));

    nano::check(result.outlines > 0, "the group has outlines");
    nano::check(result.missing == 0, "every outline has a record");

    if (expectation.exact)
    {
        nano::check(result.same == result.outlines, "every outline is the same");
        return;
    }

    nano::check(result.same >= expectation.minimumSame,
                "as many outlines the same as measured");
    nano::check(result.largestDistance <= expectation.maxDistance,
                "largest distance within the measured bound");
}

constexpr auto thinRoute = "lines at most a pixel wide: column profile a level or "
                           "two apart, joins between x- and y-stepped segments "
                           "and thin curves not modelled";
constexpr auto offsetCurves =
    "offset curves approximated, CoreGraphics' subdivision not replicated";
constexpr auto outlineFill = "the outline filled, a level apart on edge pixels";
constexpr auto nearReversal = "round joins turning within 1e-9 of 180 degrees";
constexpr auto curveDashes = "dashes on curves measured along a polyline";

#define EACP_CANVAS_STROKE_TEST(registration, testName, set, ...)                   \
    auto registration = nano::test(testName) = []                                   \
    { checkStrokeGroup(testName, set, Expectation {__VA_ARGS__}); }

#define EACP_CANVAS_OUTLINE_TEST(registration, testName, set, ...)                  \
    auto registration = nano::test(testName) = []                                   \
    { checkOutlineGroup(testName, set, OutlineExpectation {__VA_ARGS__}); }

const auto probe1 = strokeSet("s-probe1");
const auto probe2 = strokeSet("s-probe2");
const auto probe3 = strokeSet("s-probe3");
const auto probe4 = strokeSet("s-probe4");
const auto probe5 = strokeSet("s-probe5");
const auto probe6 = strokeSet("s-probe6");
const auto heldOut = strokeSet("s-heldout2");

// CoreGraphics' reference scenes.
EACP_CANVAS_STROKE_TEST(tStrokeRefWidth,
                        "Canvas/Stroke/referenceWidth",
                        referenceSet,
                        "stroke/width",
                        false,
                        134,
                        43,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tStrokeRefStyle,
                        "Canvas/Stroke/referenceStyle",
                        referenceSet,
                        "stroke/style",
                        false,
                        24,
                        1,
                        outlineFill);
EACP_CANVAS_STROKE_TEST(tStrokeRefCurve,
                        "Canvas/Stroke/referenceCurve",
                        referenceSet,
                        "stroke/curve",
                        false,
                        116,
                        18,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeRefDash,
                        "Canvas/Stroke/referenceDash",
                        referenceSet,
                        "stroke/dash",
                        false,
                        20,
                        1,
                        outlineFill);
EACP_CANVAS_STROKE_TEST(tStrokeRefDashedRect,
                        "Canvas/Stroke/referenceDashedRect",
                        referenceSet,
                        "stroke/dashedRect");
EACP_CANVAS_STROKE_TEST(tStrokeRefScaled,
                        "Canvas/Stroke/referenceScaled",
                        referenceSet,
                        "stroke/scaled",
                        false,
                        9,
                        1,
                        outlineFill);

// The sweeps the stroke rules were read from.
EACP_CANVAS_STROKE_TEST(tStrokeZero, "Canvas/Stroke/zeroLength", probe1, "p1/zero");
EACP_CANVAS_STROKE_TEST(tStrokeMiterExact,
                        "Canvas/Stroke/miterLimitExact",
                        probe1,
                        "p1/miterexact");
EACP_CANVAS_STROKE_TEST(tStrokeMiter,
                        "Canvas/Stroke/miter",
                        probe1,
                        "p1/miter",
                        false,
                        20,
                        1,
                        outlineFill);
EACP_CANVAS_STROKE_TEST(tStrokeStyle,
                        "Canvas/Stroke/style",
                        probe1,
                        "p1/style",
                        false,
                        675,
                        3,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tStrokeClosed,
                        "Canvas/Stroke/closed",
                        probe1,
                        "p1/closed",
                        false,
                        14,
                        1,
                        outlineFill);
EACP_CANVAS_STROKE_TEST(tStrokeRepeat,
                        "Canvas/Stroke/repeatedPoints",
                        probe1,
                        "p1/repeat",
                        false,
                        16,
                        1,
                        outlineFill);
EACP_CANVAS_STROKE_TEST(tStrokeBack,
                        "Canvas/Stroke/turnBack",
                        probe1,
                        "p1/back",
                        false,
                        22,
                        1,
                        outlineFill);
EACP_CANVAS_STROKE_TEST(
    tStrokeRect, "Canvas/Stroke/rect", probe1, "p1/rect", false, 2, 1, outlineFill);
EACP_CANVAS_STROKE_TEST(tStrokeEllipse,
                        "Canvas/Stroke/ellipse",
                        probe1,
                        "p1/ellipse",
                        false,
                        672,
                        13,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeRoundedRect,
                        "Canvas/Stroke/roundedRect",
                        probe1,
                        "p1/rrect",
                        false,
                        342,
                        4,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeCurveS,
                        "Canvas/Stroke/curveS",
                        probe1,
                        "p1/curve/s",
                        false,
                        466,
                        18,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeCurveLoop,
                        "Canvas/Stroke/curveLoop",
                        probe1,
                        "p1/curve/loop",
                        false,
                        294,
                        22,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeCurveCusp,
                        "Canvas/Stroke/curveCusp",
                        probe1,
                        "p1/curve/cusp",
                        false,
                        204,
                        176,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeCurveTight,
                        "Canvas/Stroke/curveTight",
                        probe1,
                        "p1/curve/tight",
                        false,
                        88,
                        28,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeCurveWide,
                        "Canvas/Stroke/curveWide",
                        probe1,
                        "p1/curve/wide",
                        false,
                        276,
                        18,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeCurveQuad,
                        "Canvas/Stroke/curveQuad",
                        probe1,
                        "p1/curve/quad",
                        false,
                        370,
                        32,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeCurveLine,
                        "Canvas/Stroke/curveStraight",
                        probe1,
                        "p1/curve/line",
                        false,
                        10,
                        1,
                        outlineFill);
EACP_CANVAS_STROKE_TEST(tStrokeCurveJoin,
                        "Canvas/Stroke/curveJoinLine",
                        probe1,
                        "p1/curve/joinline",
                        false,
                        180,
                        6,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeCurveThin,
                        "Canvas/Stroke/curveThin",
                        probe1,
                        "p1/curve/thin",
                        false,
                        266,
                        38,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tStrokeWidth,
                        "Canvas/Stroke/width",
                        probe1,
                        "p1/width",
                        false,
                        1396,
                        73,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(
    tStrokeAxis, "Canvas/Stroke/axis", probe1, "p1/axis", false, 3, 1, thinRoute);
EACP_CANVAS_STROKE_TEST(tStrokeAxisRect,
                        "Canvas/Stroke/axisRect",
                        probe1,
                        "p1/axisrect",
                        false,
                        7,
                        35,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tStrokeThin,
                        "Canvas/Stroke/thinLines",
                        probe2,
                        "p2/thin",
                        false,
                        5266,
                        64,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tStrokeDashLine,
                        "Canvas/Stroke/dashLine",
                        probe4,
                        "p4/line",
                        false,
                        366,
                        3,
                        outlineFill);
EACP_CANVAS_STROKE_TEST(tStrokeDashCorner,
                        "Canvas/Stroke/dashCorner",
                        probe4,
                        "p4/corner",
                        false,
                        52,
                        1,
                        outlineFill);
EACP_CANVAS_STROKE_TEST(tStrokeDashClosed,
                        "Canvas/Stroke/dashClosed",
                        probe4,
                        "p4/closed",
                        false,
                        64,
                        1,
                        outlineFill);
EACP_CANVAS_STROKE_TEST(tStrokeDashRect,
                        "Canvas/Stroke/dashRect",
                        probe4,
                        "p4/rect",
                        false,
                        112,
                        1,
                        outlineFill);
EACP_CANVAS_STROKE_TEST(tStrokeDashCurve,
                        "Canvas/Stroke/dashCurve",
                        probe4,
                        "p4/curve",
                        false,
                        732,
                        7,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeDashZero,
                        "Canvas/Stroke/dashZeroLength",
                        probe4,
                        "p4/zero");
EACP_CANVAS_STROKE_TEST(tStrokeTransform,
                        "Canvas/Stroke/transform",
                        probe4,
                        "p4/ctm",
                        false,
                        1585,
                        17,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tStrokeTransformKinds,
                        "Canvas/Stroke/transformKinds",
                        probe5,
                        "p5/ctm",
                        false,
                        774,
                        30,
                        thinRoute);

// Random scenes recorded after the rules were fixed.
EACP_CANVAS_STROKE_TEST(tStrokeHeldPolyline,
                        "Canvas/Stroke/heldOutPolyline",
                        heldOut,
                        "hs/polyline",
                        false,
                        1183,
                        33,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tStrokeHeldClosed,
                        "Canvas/Stroke/heldOutClosed",
                        heldOut,
                        "hs/closed",
                        false,
                        1042,
                        25,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tStrokeHeldCurve,
                        "Canvas/Stroke/heldOutCurve",
                        heldOut,
                        "hs/curve",
                        false,
                        3867,
                        115,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeHeldShape,
                        "Canvas/Stroke/heldOutShape",
                        heldOut,
                        "hs/shape",
                        false,
                        1206,
                        73,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeHeldDash,
                        "Canvas/Stroke/heldOutDash",
                        heldOut,
                        "hs/dash",
                        false,
                        1337,
                        211,
                        offsetCurves);
EACP_CANVAS_STROKE_TEST(tStrokeHeldThin,
                        "Canvas/Stroke/heldOutThin",
                        heldOut,
                        "hs/thin",
                        false,
                        2062,
                        103,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tStrokeHeldTransform,
                        "Canvas/Stroke/heldOutTransform",
                        heldOut,
                        "hs/ctm",
                        false,
                        1325,
                        84,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tStrokeHeldColour,
                        "Canvas/Stroke/heldOutColour",
                        heldOut,
                        "hs/colour",
                        false,
                        293,
                        94,
                        thinRoute);

// Thin lines: sub-pixel sweeps, ends, widths, overlaps and joints.
const auto probe7 = strokeSet("s-probe7");
const auto probe8 = strokeSet("s-probe8");
const auto probe9 = strokeSet("s-probe9");
const auto probe10 = strokeSet("s-probe10");

EACP_CANVAS_STROKE_TEST(
    tThinHorizontal, "Canvas/Stroke/thinHorizontal", probe7, "p7/h", true);
EACP_CANVAS_STROKE_TEST(
    tThinVertical, "Canvas/Stroke/thinVertical", probe7, "p7/v", true);
EACP_CANVAS_STROKE_TEST(
    tThinEnd, "Canvas/Stroke/thinLevelEnd", probe7, "p7/end", true);
EACP_CANVAS_STROKE_TEST(
    tThinStart, "Canvas/Stroke/thinLevelStart", probe7, "p7/start", true);
EACP_CANVAS_STROKE_TEST(tThinOffAxis,
                        "Canvas/Stroke/thinOffAxisLevel",
                        probe7,
                        "p7/hx",
                        false,
                        50,
                        1,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinSlopes,
                        "Canvas/Stroke/thinSlopes",
                        probe7,
                        "p7/s",
                        false,
                        8442,
                        3,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinSlopedEnd,
                        "Canvas/Stroke/thinSlopedEnd",
                        probe7,
                        "p7/endd",
                        false,
                        840,
                        1,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinShort,
                        "Canvas/Stroke/thinShortLevel",
                        probe7,
                        "p7/short",
                        false,
                        12,
                        1,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinShortSloped,
                        "Canvas/Stroke/thinShortSloped",
                        probe7,
                        "p7/shortd",
                        false,
                        100,
                        36,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinWidths,
                        "Canvas/Stroke/thinWidths",
                        probe7,
                        "p7/w",
                        false,
                        2045,
                        10,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinTinyWidths,
                        "Canvas/Stroke/thinTinyWidths",
                        probe7,
                        "p7/wtiny",
                        false,
                        3,
                        1,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinTransforms,
                        "Canvas/Stroke/thinTransforms",
                        probe7,
                        "p7/ctm",
                        false,
                        104,
                        9,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(
    tThinCaps, "Canvas/Stroke/thinCaps", probe7, "p7/cap", false, 45, 2, thinRoute);
EACP_CANVAS_STROKE_TEST(tThinStartSweep,
                        "Canvas/Stroke/thinStartSweep",
                        probe8,
                        "p8/start",
                        false,
                        1276,
                        6,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinEndSweep,
                        "Canvas/Stroke/thinEndSweep",
                        probe8,
                        "p8/end",
                        false,
                        1049,
                        9,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinReversed,
                        "Canvas/Stroke/thinReversed",
                        probe8,
                        "p8/rev",
                        false,
                        1276,
                        6,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinGrid,
                        "Canvas/Stroke/thinGrid",
                        probe8,
                        "p8/grid",
                        false,
                        305,
                        8,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinJoints,
                        "Canvas/Stroke/thinJoints",
                        probe8,
                        "p8/joint",
                        false,
                        112,
                        66,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinNarrowJoints,
                        "Canvas/Stroke/thinNarrowJoints",
                        probe8,
                        "p8/jointw",
                        false,
                        67,
                        33,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinCrossings,
                        "Canvas/Stroke/thinCrossings",
                        probe8,
                        "p8/cross",
                        false,
                        223,
                        19,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinOverlaps,
                        "Canvas/Stroke/thinOverlaps",
                        probe8,
                        "p8/overlap",
                        false,
                        94,
                        28,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinTriangle,
                        "Canvas/Stroke/thinTriangle",
                        probe8,
                        "p8/tri",
                        false,
                        70,
                        6,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinRightTriangle,
                        "Canvas/Stroke/thinRightTriangle",
                        probe8,
                        "p8/trih",
                        false,
                        44,
                        8,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinColour,
                        "Canvas/Stroke/thinColour",
                        probe8,
                        "p8/color",
                        false,
                        160,
                        9,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinScaledTransforms,
                        "Canvas/Stroke/thinScaledTransforms",
                        probe8,
                        "p8/ctm",
                        false,
                        142,
                        2,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinJointSweep,
                        "Canvas/Stroke/thinJointSweep",
                        probe9,
                        "p9/joint",
                        false,
                        5892,
                        116,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinJointFirst,
                        "Canvas/Stroke/thinJointFirstSegment",
                        probe9,
                        "p9/first",
                        false,
                        3200,
                        12,
                        thinRoute);
EACP_CANVAS_STROKE_TEST(tThinJointSecond,
                        "Canvas/Stroke/thinJointSecondSegment",
                        probe9,
                        "p9/second",
                        false,
                        2863,
                        59,
                        thinRoute);

// Outlines against CGPathCreateCopyByStrokingPath and
// CGPathCreateCopyByDashingPath.
EACP_CANVAS_OUTLINE_TEST(tOutlineStyle,
                         "Canvas/Stroke/outlineStyle",
                         probe1,
                         "p1o/style");
EACP_CANVAS_OUTLINE_TEST(tOutlineMiter,
                         "Canvas/Stroke/outlineMiter",
                         probe1,
                         "p1o/miter");
EACP_CANVAS_OUTLINE_TEST(tOutlineMiterExact,
                         "Canvas/Stroke/outlineMiterExact",
                         probe1,
                         "p1o/miterexact");
EACP_CANVAS_OUTLINE_TEST(tOutlineZero,
                         "Canvas/Stroke/outlineZero",
                         probe1,
                         "p1o/zero");
EACP_CANVAS_OUTLINE_TEST(tOutlineClosed,
                         "Canvas/Stroke/outlineClosed",
                         probe1,
                         "p1o/closed");
EACP_CANVAS_OUTLINE_TEST(tOutlineRepeat,
                         "Canvas/Stroke/outlineRepeat",
                         probe1,
                         "p1o/repeat");
EACP_CANVAS_OUTLINE_TEST(tOutlineRect,
                         "Canvas/Stroke/outlineRect",
                         probe1,
                         "p1o/rect");
EACP_CANVAS_OUTLINE_TEST(tOutlineAxis,
                         "Canvas/Stroke/outlineAxis",
                         probe1,
                         "p1o/axis");
EACP_CANVAS_OUTLINE_TEST(tOutlineBack,
                         "Canvas/Stroke/outlineTurnBack",
                         probe1,
                         "p1o/back",
                         false,
                         9,
                         0.0002,
                         nearReversal);
EACP_CANVAS_OUTLINE_TEST(tOutlineDrop,
                         "Canvas/Stroke/outlineJoinDrop",
                         probe2,
                         "p2o/drop");
EACP_CANVAS_OUTLINE_TEST(tOutlineMiter2,
                         "Canvas/Stroke/outlineMiterThreshold",
                         probe2,
                         "p2o/miter");
EACP_CANVAS_OUTLINE_TEST(tOutlineBack180,
                         "Canvas/Stroke/outlineBack180",
                         probe2,
                         "p2o/back180");
EACP_CANVAS_OUTLINE_TEST(tOutlineNear180,
                         "Canvas/Stroke/outlineNear180",
                         probe2,
                         "p2o/near180",
                         false,
                         14,
                         0.0003,
                         nearReversal);
EACP_CANVAS_OUTLINE_TEST(tOutlineCurveS,
                         "Canvas/Stroke/outlineCurveS",
                         probe3,
                         "p3o/s",
                         false,
                         0,
                         0.1,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineCurveSym,
                         "Canvas/Stroke/outlineCurveSymmetric",
                         probe3,
                         "p3o/sym",
                         false,
                         0,
                         0.09,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineCurveBump,
                         "Canvas/Stroke/outlineCurveBump",
                         probe3,
                         "p3o/bump",
                         false,
                         0,
                         0.1,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineCurveArch,
                         "Canvas/Stroke/outlineCurveArch",
                         probe3,
                         "p3o/arch",
                         false,
                         0,
                         0.017,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineCurveGentle,
                         "Canvas/Stroke/outlineCurveGentle",
                         probe3,
                         "p3o/gentle",
                         false,
                         6,
                         0.001,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineCurveQuadA,
                         "Canvas/Stroke/outlineCurveQuadA",
                         probe3,
                         "p3o/quadA",
                         false,
                         0,
                         0.078,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineCurveQuadB,
                         "Canvas/Stroke/outlineCurveQuadB",
                         probe3,
                         "p3o/quadB",
                         false,
                         4,
                         0.027,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineCurveCusp,
                         "Canvas/Stroke/outlineCurveCusp",
                         probe3,
                         "p3o/cusp",
                         false,
                         0,
                         4.6,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineCurveLine,
                         "Canvas/Stroke/outlineCurveStraight",
                         probe3,
                         "p3o/line",
                         false,
                         0,
                         1e-12,
                         "straight curves kept as curves, CoreGraphics' are lines");
EACP_CANVAS_OUTLINE_TEST(tOutlineDashLine,
                         "Canvas/Stroke/outlineDashLine",
                         probe4,
                         "p4o/line");
EACP_CANVAS_OUTLINE_TEST(tOutlineDashCorner,
                         "Canvas/Stroke/outlineDashCorner",
                         probe4,
                         "p4o/corner");
EACP_CANVAS_OUTLINE_TEST(tOutlineDashClosed,
                         "Canvas/Stroke/outlineDashClosed",
                         probe4,
                         "p4o/closed");
EACP_CANVAS_OUTLINE_TEST(tOutlineDashRect,
                         "Canvas/Stroke/outlineDashRect",
                         probe4,
                         "p4o/rect");
EACP_CANVAS_OUTLINE_TEST(tOutlineDashZero,
                         "Canvas/Stroke/outlineDashZero",
                         probe4,
                         "p4o/zero");
EACP_CANVAS_OUTLINE_TEST(tDashesLine,
                         "Canvas/Stroke/dashesLine",
                         probe4,
                         "p4d/line");
EACP_CANVAS_OUTLINE_TEST(tDashesCorner,
                         "Canvas/Stroke/dashesCorner",
                         probe4,
                         "p4d/corner");
EACP_CANVAS_OUTLINE_TEST(tDashesClosed,
                         "Canvas/Stroke/dashesClosed",
                         probe4,
                         "p4d/closed");
EACP_CANVAS_OUTLINE_TEST(tDashesCurve,
                         "Canvas/Stroke/dashesCurve",
                         probe4,
                         "p4d/curve");
EACP_CANVAS_OUTLINE_TEST(tDashesEllipse,
                         "Canvas/Stroke/dashesEllipse",
                         probe4,
                         "p4d/ellipse");
EACP_CANVAS_OUTLINE_TEST(tDashesZero,
                         "Canvas/Stroke/dashesZero",
                         probe4,
                         "p4d/zero");
EACP_CANVAS_OUTLINE_TEST(tOutlineSmallTurns,
                         "Canvas/Stroke/outlineSmallTurns",
                         probe5,
                         "p5o");
EACP_CANVAS_OUTLINE_TEST(tOutlinePivot,
                         "Canvas/Stroke/outlineInnerPivot",
                         probe6,
                         "p6o/pivot");
EACP_CANVAS_OUTLINE_TEST(tOutlineTiny,
                         "Canvas/Stroke/outlineTinySegment",
                         probe6,
                         "p6o/tiny");
EACP_CANVAS_OUTLINE_TEST(tOutlineTinyEnd,
                         "Canvas/Stroke/outlineTinyEndSegment",
                         probe6,
                         "p6o/tinyend");

EACP_CANVAS_OUTLINE_TEST(tOutlineHeldPolyline,
                         "Canvas/Stroke/heldOutOutlinePolyline",
                         heldOut,
                         "hso/polyline");
EACP_CANVAS_OUTLINE_TEST(tOutlineHeldClosed,
                         "Canvas/Stroke/heldOutOutlineClosed",
                         heldOut,
                         "hso/closed");
EACP_CANVAS_OUTLINE_TEST(tOutlineHeldThin,
                         "Canvas/Stroke/heldOutOutlineThin",
                         heldOut,
                         "hso/thin");
EACP_CANVAS_OUTLINE_TEST(tOutlineHeldCurve,
                         "Canvas/Stroke/heldOutOutlineCurve",
                         heldOut,
                         "hso/curve",
                         false,
                         3,
                         4.8,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineHeldShape,
                         "Canvas/Stroke/heldOutOutlineShape",
                         heldOut,
                         "hso/shape",
                         false,
                         7,
                         0.11,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineHeldDash,
                         "Canvas/Stroke/heldOutOutlineDash",
                         heldOut,
                         "hso/dash",
                         false,
                         27,
                         0.11,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineHeldTransform,
                         "Canvas/Stroke/heldOutOutlineTransform",
                         heldOut,
                         "hso/ctm",
                         false,
                         18,
                         0.18,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineHeldColour,
                         "Canvas/Stroke/heldOutOutlineColour",
                         heldOut,
                         "hso/colour",
                         false,
                         12,
                         0.11,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tDashesHeld,
                         "Canvas/Stroke/heldOutDashes",
                         heldOut,
                         "hsd",
                         false,
                         46,
                         0.18,
                         curveDashes);

// A quarter arc and a gentle cubic, by width and by curvature.
EACP_CANVAS_OUTLINE_TEST(tOutlineArcWidths,
                         "Canvas/Stroke/outlineArcWidths",
                         probe10,
                         "p10o/arcw",
                         false,
                         79,
                         0.0082,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineArcRadii,
                         "Canvas/Stroke/outlineArcRadii",
                         probe10,
                         "p10o/arcr",
                         false,
                         76,
                         0.00085,
                         offsetCurves);
EACP_CANVAS_OUTLINE_TEST(tOutlineGentleWidths,
                         "Canvas/Stroke/outlineGentleWidths",
                         probe10,
                         "p10o/gentlew");
EACP_CANVAS_OUTLINE_TEST(tOutlineGentleHeights,
                         "Canvas/Stroke/outlineGentleHeights",
                         probe10,
                         "p10o/gentleh",
                         false,
                         32,
                         0.068,
                         offsetCurves);
} // namespace CanvasStrokeTests
