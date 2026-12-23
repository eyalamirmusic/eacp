#include "Common.h"

using namespace CanvasTesting;

namespace CanvasCubicTests
{
struct CubicData
{
    Vector<Scene> scenes;
    Records records;
};

std::optional<CubicData> loadCubic(const std::string& sceneFile,
                                   const std::string& recordFile)
{
    auto directory =
        dataDirectory("EACP_CANVAS_HELDOUT_DIR", EACP_CANVAS_HELDOUT_DIR);

    if (!directory)
        return std::nullopt;

    auto data = CubicData {readScenes(*directory / sceneFile),
                           readRecords(*directory / recordFile)};

    if (data.scenes.empty() || data.records.empty())
        return std::nullopt;

    return data;
}

const std::optional<CubicData>& synthesizedCubics()
{
    static const auto data = loadCubic("h-cubicfit.txt", "h-cubicfit.bin");
    return data;
}

const std::optional<CubicData>& libreBodoniUnfitted()
{
    static const auto data = loadCubic("h-unfit2.txt", "h-unfit2.bin");
    return data;
}

const std::optional<CubicData>& cubicFontsHeldOut()
{
    static const auto data =
        loadCubic("h-cubic1-bylevel-replay.txt", "h-cubic1-bylevel.bin");
    return data;
}

void checkCubicGroup(const std::optional<CubicData>& data,
                     const std::string& files,
                     const std::string& test,
                     const Expectation& expectation)
{
    if (!data)
    {
        reportSkipped(test, "no " + files + "; set EACP_CANVAS_HELDOUT_DIR");
        return;
    }

    checkExpectation(data->scenes, data->records, expectation);
}

#define EACP_CANVAS_CUBIC_FIT_TEST(registration, testName, ...)                     \
    auto registration = nano::test(testName) = []                                   \
    {                                                                               \
        checkCubicGroup(synthesizedCubics(),                                        \
                        "h-cubicfit.txt and h-cubicfit.bin",                        \
                        testName,                                                   \
                        Expectation {__VA_ARGS__});                                 \
    }

#define EACP_CANVAS_CUBIC_BODONI_TEST(registration, testName, ...)                  \
    auto registration = nano::test(testName) = []                                   \
    {                                                                               \
        checkCubicGroup(libreBodoniUnfitted(),                                      \
                        "h-unfit2.txt and h-unfit2.bin",                            \
                        testName,                                                   \
                        Expectation {__VA_ARGS__});                                 \
    }

#define EACP_CANVAS_CUBIC_HELDOUT_TEST(registration, testName, ...)                 \
    auto registration = nano::test(testName) = []                                   \
    {                                                                               \
        checkCubicGroup(cubicFontsHeldOut(),                                        \
                        "h-cubic1-bylevel-replay.txt and h-cubic1-bylevel.bin",     \
                        testName,                                                   \
                        Expectation {__VA_ARGS__});                                 \
    }

constexpr auto cubicResidue = "cubic flattening; glyph rasterizer residue";
constexpr auto cubicSmoothed =
    "cubic flattening; smoothing notches at curve extremes not modelled";

EACP_CANVAS_CUBIC_FIT_TEST(tCubicShapes1000,
                           "Canvas/Cubic/shapes1000",
                           "cfit/SyCff1000.otf",
                           false,
                           808,
                           3,
                           cubicResidue);
EACP_CANVAS_CUBIC_FIT_TEST(tCubicShapes2048,
                           "Canvas/Cubic/shapes2048",
                           "cfit/SyCff2048.otf",
                           false,
                           1322,
                           4,
                           cubicResidue);
EACP_CANVAS_CUBIC_FIT_TEST(tCubicRandom1000,
                           "Canvas/Cubic/random1000",
                           "cfit/SyRand1.otf",
                           false,
                           1041,
                           3,
                           cubicResidue);
EACP_CANVAS_CUBIC_FIT_TEST(tCubicRandom2048,
                           "Canvas/Cubic/random2048",
                           "cfit/SyRand2.otf",
                           false,
                           950,
                           3,
                           cubicResidue);
EACP_CANVAS_CUBIC_BODONI_TEST(tCubicBodoni10,
                              "Canvas/Cubic/libreBodoni10",
                              "hu2/LibreBodoni-Regular.otf/10.001/plain",
                              false,
                              18,
                              1,
                              cubicResidue);
EACP_CANVAS_CUBIC_BODONI_TEST(tCubicBodoni13,
                              "Canvas/Cubic/libreBodoni13",
                              "hu2/LibreBodoni-Regular.otf/13.001/plain",
                              false,
                              30,
                              1,
                              cubicResidue);
EACP_CANVAS_CUBIC_BODONI_TEST(tCubicBodoni10Smooth,
                              "Canvas/Cubic/libreBodoni10Smooth",
                              "hu2/LibreBodoni-Regular.otf/10.001/smooth",
                              false,
                              205,
                              5,
                              cubicSmoothed);
EACP_CANVAS_CUBIC_BODONI_TEST(tCubicBodoni13Smooth,
                              "Canvas/Cubic/libreBodoni13Smooth",
                              "hu2/LibreBodoni-Regular.otf/13.001/smooth",
                              false,
                              304,
                              7,
                              cubicSmoothed);
EACP_CANVAS_CUBIC_HELDOUT_TEST(tCubicAcademico,
                               "Canvas/Cubic/heldOutAcademico",
                               "hc1/plain/Academico-Regular.otf",
                               false,
                               980,
                               1,
                               cubicResidue);
EACP_CANVAS_CUBIC_HELDOUT_TEST(tCubicStix,
                               "Canvas/Cubic/heldOutStixGeneral",
                               "hc1/plain/STIXGeneral.otf",
                               false,
                               950,
                               2,
                               cubicResidue);
EACP_CANVAS_CUBIC_HELDOUT_TEST(tCubicGoldenAge,
                               "Canvas/Cubic/heldOutGoldenAge",
                               "hc1/plain/GoldenAge.otf",
                               false,
                               1077,
                               2,
                               cubicResidue);
EACP_CANVAS_CUBIC_HELDOUT_TEST(tCubicHiragino,
                               "Canvas/Cubic/heldOutHiraginoSansGB",
                               "hc1/plain/HiraginoSansGB-W3",
                               false,
                               1463,
                               2,
                               cubicResidue);
EACP_CANVAS_CUBIC_HELDOUT_TEST(tCubicHeldOutSmooth0,
                               "Canvas/Cubic/heldOutSmooth0",
                               "hc1/smooth/0",
                               false,
                               8693,
                               46,
                               cubicSmoothed);
EACP_CANVAS_CUBIC_HELDOUT_TEST(tCubicHeldOutSmooth4,
                               "Canvas/Cubic/heldOutSmooth4",
                               "hc1/smooth/4",
                               false,
                               8882,
                               47,
                               cubicSmoothed);
} // namespace CanvasCubicTests
