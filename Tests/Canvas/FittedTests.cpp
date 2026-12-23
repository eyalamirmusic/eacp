#include "Common.h"

using namespace CanvasTesting;

namespace CanvasFittedTests
{
struct FittedData
{
    Vector<Scene> scenes;
    Records records;
};

std::optional<FittedData> loadFitted(const std::optional<FilePath>& sceneDirectory,
                                     const std::string& sceneFile,
                                     const std::optional<FilePath>& recordDirectory,
                                     std::initializer_list<std::string> recordFiles)
{
    if (!sceneDirectory || !recordDirectory)
        return std::nullopt;

    auto data = FittedData {readScenes(*sceneDirectory / sceneFile), {}};

    for (const auto& file: recordFiles)
    {
        auto records = readRecords(*recordDirectory / file);

        if (records.empty())
            return std::nullopt;

        data.records.merge(records);
    }

    if (data.scenes.empty())
        return std::nullopt;

    return data;
}

std::optional<FilePath> heldOutDirectory()
{
    return dataDirectory("EACP_CANVAS_HELDOUT_DIR", EACP_CANVAS_HELDOUT_DIR);
}

std::optional<FilePath> referenceDirectory()
{
    return dataDirectory("EACP_CANVAS_REFERENCE_DIR", EACP_CANVAS_REFERENCE_DIR);
}

// The oracle's glyph scenes, with DejaVu Sans's zones recorded beside the
// held-out data.
const std::optional<FittedData>& referenceWithZones()
{
    static const auto data = loadFitted(
        referenceDirectory(), "scenes.txt", referenceDirectory(), {"reference.bin"});
    static const auto withZones = [&]() -> std::optional<FittedData>
    {
        auto zonesDirectory = heldOutDirectory();

        if (!data || !zonesDirectory)
            return std::nullopt;

        auto zones = readRecords(*zonesDirectory / "h-zones-dejavu.bin");

        if (zones.empty())
            return std::nullopt;

        auto merged = *data;
        merged.records.merge(zones);
        return merged;
    }();

    return withZones;
}

const std::optional<FittedData>& synthesizedBoxes()
{
    static const auto data = loadFitted(
        heldOutDirectory(), "h-box1.txt", heldOutDirectory(), {"h-box1.bin"});
    return data;
}

const std::optional<FittedData>& dejaVuHeldOut()
{
    static const auto data = loadFitted(heldOutDirectory(),
                                        "gheldout2.txt",
                                        heldOutDirectory(),
                                        {"gheldout2.bin", "h-zones-dejavu.bin"});
    return data;
}

const std::optional<FittedData>& fontsHeldOut()
{
    static const auto data = loadFitted(heldOutDirectory(),
                                        "h-heldout2.txt",
                                        heldOutDirectory(),
                                        {"h-heldout2.bin"});
    return data;
}

void checkFittedGroup(const std::optional<FittedData>& data,
                      const std::string& files,
                      const std::string& test,
                      const Expectation& expectation)
{
    if (!data)
    {
        reportSkipped(test,
                      "no " + files
                          + "; set EACP_CANVAS_REFERENCE_DIR and "
                            "EACP_CANVAS_HELDOUT_DIR");
        return;
    }

    checkExpectation(data->scenes, data->records, expectation);
}

#define EACP_CANVAS_FITTED_TEST(registration, testName, ...)                        \
    auto registration = nano::test(testName) = []                                   \
    {                                                                               \
        checkFittedGroup(referenceWithZones(),                                      \
                         "reference.bin with h-zones-dejavu.bin",                   \
                         testName,                                                  \
                         Expectation {__VA_ARGS__});                                \
    }

#define EACP_CANVAS_FITTED_BOX_TEST(registration, testName, ...)                    \
    auto registration = nano::test(testName) = []                                   \
    {                                                                               \
        checkFittedGroup(synthesizedBoxes(),                                        \
                         "h-box1.txt and h-box1.bin",                               \
                         testName,                                                  \
                         Expectation {__VA_ARGS__});                                \
    }

#define EACP_CANVAS_FITTED_DEJAVU_TEST(registration, testName, ...)                 \
    auto registration = nano::test(testName) = []                                   \
    {                                                                               \
        checkFittedGroup(dejaVuHeldOut(),                                           \
                         "gheldout2 with h-zones-dejavu.bin",                       \
                         testName,                                                  \
                         Expectation {__VA_ARGS__});                                \
    }

#define EACP_CANVAS_FITTED_FONTS_TEST(registration, testName, ...)                  \
    auto registration = nano::test(testName) = []                                   \
    {                                                                               \
        checkFittedGroup(fontsHeldOut(),                                            \
                         "h-heldout2.txt and h-heldout2.bin",                       \
                         testName,                                                  \
                         Expectation {__VA_ARGS__});                                \
    }

constexpr auto fittedPlain = "fitted; residue as unfitted";
constexpr auto fittedSmoothed =
    "fitted; smoothed round tops at the x-height and some cap decisions differ";
constexpr auto boxes = "fitted map; residue as unfitted";
constexpr auto boxesCapDecision = "fitted map; a smoothed cap decision differs";
constexpr auto heldOutFitted =
    "held out; zone decisions and in-between heights not exactly modelled";
constexpr auto heldOutCubic =
    "held out; cubic flattening not modelled, plus zone decisions";

EACP_CANVAS_FITTED_TEST(tFitted7Plain,
                        "Canvas/Fitted/glyphs7Plain",
                        "glyphs/7/plain",
                        false,
                        72,
                        1,
                        fittedPlain);
EACP_CANVAS_FITTED_TEST(tFitted7Smooth0,
                        "Canvas/Fitted/glyphs7Smooth0",
                        "glyphs/7/smooth/0",
                        false,
                        97,
                        1,
                        fittedSmoothed);
EACP_CANVAS_FITTED_TEST(tFitted7Smooth1,
                        "Canvas/Fitted/glyphs7Smooth1",
                        "glyphs/7/smooth/1",
                        false,
                        111,
                        2,
                        fittedSmoothed);
EACP_CANVAS_FITTED_TEST(tFitted7Smooth2,
                        "Canvas/Fitted/glyphs7Smooth2",
                        "glyphs/7/smooth/2",
                        false,
                        210,
                        36,
                        fittedSmoothed);
EACP_CANVAS_FITTED_TEST(tFitted10Plain,
                        "Canvas/Fitted/glyphs10Plain",
                        "glyphs/10/plain",
                        false,
                        93,
                        1,
                        fittedPlain);
EACP_CANVAS_FITTED_TEST(tFitted10Smooth0,
                        "Canvas/Fitted/glyphs10Smooth0",
                        "glyphs/10/smooth/0",
                        false,
                        288,
                        48,
                        fittedSmoothed);
EACP_CANVAS_FITTED_TEST(tFitted10Smooth1,
                        "Canvas/Fitted/glyphs10Smooth1",
                        "glyphs/10/smooth/1",
                        false,
                        242,
                        48,
                        fittedSmoothed);
EACP_CANVAS_FITTED_TEST(tFitted10Smooth2,
                        "Canvas/Fitted/glyphs10Smooth2",
                        "glyphs/10/smooth/2",
                        false,
                        323,
                        48,
                        fittedSmoothed);
EACP_CANVAS_FITTED_TEST(tFitted13Plain,
                        "Canvas/Fitted/glyphs13Plain",
                        "glyphs/13/plain",
                        false,
                        182,
                        1,
                        fittedPlain);
EACP_CANVAS_FITTED_TEST(tFitted13Smooth0,
                        "Canvas/Fitted/glyphs13Smooth0",
                        "glyphs/13/smooth/0",
                        false,
                        493,
                        42,
                        fittedSmoothed);
EACP_CANVAS_FITTED_TEST(tFitted13Smooth1,
                        "Canvas/Fitted/glyphs13Smooth1",
                        "glyphs/13/smooth/1",
                        false,
                        458,
                        41,
                        fittedSmoothed);
EACP_CANVAS_FITTED_TEST(tFitted13Smooth2,
                        "Canvas/Fitted/glyphs13Smooth2",
                        "glyphs/13/smooth/2",
                        false,
                        981,
                        51,
                        fittedSmoothed);
EACP_CANVAS_FITTED_TEST(tFitted17Plain,
                        "Canvas/Fitted/glyphs17Plain",
                        "glyphs/17/plain",
                        false,
                        229,
                        1,
                        fittedPlain);
EACP_CANVAS_FITTED_TEST(tFitted17Smooth0,
                        "Canvas/Fitted/glyphs17Smooth0",
                        "glyphs/17/smooth/0",
                        false,
                        430,
                        5,
                        fittedSmoothed);
EACP_CANVAS_FITTED_TEST(tFitted17Smooth1,
                        "Canvas/Fitted/glyphs17Smooth1",
                        "glyphs/17/smooth/1",
                        false,
                        426,
                        10,
                        fittedSmoothed);
EACP_CANVAS_FITTED_TEST(tFitted17Smooth2,
                        "Canvas/Fitted/glyphs17Smooth2",
                        "glyphs/17/smooth/2",
                        false,
                        448,
                        47,
                        fittedSmoothed);

EACP_CANVAS_FITTED_BOX_TEST(
    tFittedBoxes7, "Canvas/Fitted/boxes7", "hbox/7", false, 131, 1, boxes);
EACP_CANVAS_FITTED_BOX_TEST(
    tFittedBoxes8, "Canvas/Fitted/boxes8", "hbox/8", false, 587, 1, boxes);
EACP_CANVAS_FITTED_BOX_TEST(
    tFittedBoxes9, "Canvas/Fitted/boxes9", "hbox/9", false, 223, 1, boxes);
EACP_CANVAS_FITTED_BOX_TEST(
    tFittedBoxes10, "Canvas/Fitted/boxes10", "hbox/10", false, 334, 1, boxes);
EACP_CANVAS_FITTED_BOX_TEST(
    tFittedBoxes11, "Canvas/Fitted/boxes11", "hbox/11", false, 192, 1, boxes);
EACP_CANVAS_FITTED_BOX_TEST(
    tFittedBoxes12, "Canvas/Fitted/boxes12", "hbox/12", false, 660, 1, boxes);
EACP_CANVAS_FITTED_BOX_TEST(
    tFittedBoxes13, "Canvas/Fitted/boxes13", "hbox/13", false, 251, 1, boxes);
EACP_CANVAS_FITTED_BOX_TEST(
    tFittedBoxes14, "Canvas/Fitted/boxes14", "hbox/14", false, 431, 1, boxes);
EACP_CANVAS_FITTED_BOX_TEST(
    tFittedBoxes15, "Canvas/Fitted/boxes15", "hbox/15", false, 459, 1, boxes);
EACP_CANVAS_FITTED_BOX_TEST(tFittedBoxes16,
                            "Canvas/Fitted/boxes16",
                            "hbox/16",
                            false,
                            1601,
                            18,
                            boxesCapDecision);
EACP_CANVAS_FITTED_BOX_TEST(
    tFittedBoxes17, "Canvas/Fitted/boxes17", "hbox/17", false, 329, 1, boxes);
EACP_CANVAS_FITTED_BOX_TEST(
    tFittedBoxes18, "Canvas/Fitted/boxes18", "hbox/18", false, 555, 1, boxes);

EACP_CANVAS_FITTED_DEJAVU_TEST(tFittedDejaVu8,
                               "Canvas/Fitted/heldOutDejaVu8",
                               "ho/DejaVuSans.ttf/8",
                               false,
                               8067,
                               130,
                               heldOutFitted);
EACP_CANVAS_FITTED_DEJAVU_TEST(tFittedDejaVu12,
                               "Canvas/Fitted/heldOutDejaVu12",
                               "ho/DejaVuSans.ttf/12",
                               false,
                               2784,
                               31,
                               heldOutFitted);
EACP_CANVAS_FITTED_DEJAVU_TEST(tFittedDejaVu15,
                               "Canvas/Fitted/heldOutDejaVu15",
                               "ho/DejaVuSans.ttf/15",
                               false,
                               4239,
                               54,
                               heldOutFitted);

EACP_CANVAS_FITTED_FONTS_TEST(tFittedGeorgia,
                              "Canvas/Fitted/heldOutGeorgia",
                              "hh2/Georgia.ttf",
                              false,
                              7289,
                              254,
                              heldOutFitted);
EACP_CANVAS_FITTED_FONTS_TEST(tFittedTimesNewRoman,
                              "Canvas/Fitted/heldOutTimesNewRoman",
                              "hh2/TimesNewRoman.ttf",
                              false,
                              8005,
                              221,
                              heldOutFitted);
EACP_CANVAS_FITTED_FONTS_TEST(tFittedGeneva,
                              "Canvas/Fitted/heldOutGeneva",
                              "hh2/Geneva.ttf",
                              false,
                              21780,
                              253,
                              heldOutFitted);
EACP_CANVAS_FITTED_FONTS_TEST(tFittedHelvetica,
                              "Canvas/Fitted/heldOutHelvetica",
                              "hh2/Helvetica",
                              false,
                              17785,
                              211,
                              heldOutFitted);
EACP_CANVAS_FITTED_FONTS_TEST(tFittedTimes,
                              "Canvas/Fitted/heldOutTimes",
                              "hh2/Times-Roman",
                              false,
                              26779,
                              253,
                              heldOutFitted);
EACP_CANVAS_FITTED_FONTS_TEST(tFittedMenlo,
                              "Canvas/Fitted/heldOutMenlo",
                              "hh2/Menlo-Regular",
                              false,
                              17813,
                              255,
                              heldOutFitted);
EACP_CANVAS_FITTED_FONTS_TEST(tFittedLibreBodoni,
                              "Canvas/Fitted/heldOutLibreBodoni",
                              "hh2/LibreBodoni-Regular.otf",
                              false,
                              22751,
                              251,
                              heldOutCubic);
} // namespace CanvasFittedTests
