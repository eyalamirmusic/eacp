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

struct SecondFitWidth
{
    std::string font;
    double knotWidth = defaultKnotWidth;
};

std::optional<FittedData> heldOutScenesNaming(const std::string& part)
{
    const auto& all = fontsHeldOut();

    if (!all)
        return std::nullopt;

    auto data = FittedData {{}, all->records};

    for (const auto& scene: all->scenes)
        if (scene.name.find(part) != std::string::npos)
            data.scenes.add(scene);

    return data;
}

std::optional<FittedData> withSecondFit(const std::optional<FittedData>& data)
{
    if (!data)
        return std::nullopt;

    auto fitted = *data;

    for (const auto& [font, knotWidth]:
         {SecondFitWidth {"Helvetica", 85.0 / 2048},
          SecondFitWidth {"Times-Roman", 37.5 / 2048},
          SecondFitWidth {"Menlo-Regular", 82.5 / 2048},
          SecondFitWidth {"Geneva.ttf", 83.5 / 2048}})
        fitted.records["zones/" + font].bytes +=
            Strings::format("fit 2\nknotWidth {}\n", knotWidth);

    return fitted;
}

const std::optional<FittedData>& unsmoothedFirstFit()
{
    static const auto data = heldOutScenesNaming("/plain/");
    return data;
}

const std::optional<FittedData>& unsmoothedSecondFit()
{
    static const auto data = withSecondFit(unsmoothedFirstFit());
    return data;
}

const std::optional<FittedData>& smoothedFirstFit()
{
    static const auto data = heldOutScenesNaming("/smooth/");
    return data;
}

const std::optional<FittedData>& smoothedSecondFit()
{
    static const auto data = withSecondFit(smoothedFirstFit());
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

#define EACP_CANVAS_FIRST_FIT_TEST(registration, testName, ...)                     \
    auto registration = nano::test(testName) = []                                   \
    {                                                                               \
        checkFittedGroup(unsmoothedFirstFit(),                                      \
                         "h-heldout2.txt and h-heldout2.bin",                       \
                         testName,                                                  \
                         Expectation {__VA_ARGS__});                                \
    }

struct SizeBound
{
    int size = 0;
    int maxDifferingPixels = 0;
    int maxDifference = 0;
    std::string why = "second fit; residue as unfitted";
};

void checkBySize(const std::optional<FittedData>& data,
                 const std::string& test,
                 const std::string& font,
                 const Vector<SizeBound>& bounds)
{
    for (const auto& bound: bounds)
        checkFittedGroup(data,
                         "h-heldout2.txt and h-heldout2.bin",
                         test,
                         {"hh2/" + font + "/" + std::to_string(bound.size),
                          false,
                          bound.maxDifferingPixels,
                          bound.maxDifference,
                          bound.why});
}

void checkSecondFit(const std::string& test,
                    const std::string& font,
                    const Vector<SizeBound>& bounds)
{
    checkBySize(unsmoothedSecondFit(), test, font, bounds);
}

struct MeasuredBound
{
    int maxDifferingPixels = 0;
    int maxDifference = 0;
};

constexpr auto smoothedCurves = "smoothed second fit; mostly at curves";

void checkSmoothedFits(const std::string& test,
                       const std::string& font,
                       const MeasuredBound& firstFit,
                       const Vector<SizeBound>& secondFit)
{
    checkFittedGroup(
        smoothedFirstFit(),
        "h-heldout2.txt and h-heldout2.bin",
        test,
        {"hh2/" + font,
         false,
         firstFit.maxDifferingPixels,
         firstFit.maxDifference,
         "smoothed; the first fit on a font CoreText gives the second"});
    checkBySize(smoothedSecondFit(), test, font, secondFit);
}

constexpr auto fittedPlain = "fitted; residue as unfitted";
constexpr auto fittedSmoothed =
    "fitted; smoothed round tops at the x-height and some cap decisions differ";
constexpr auto boxes = "fitted map; residue as unfitted";
constexpr auto boxesCapDecision = "fitted map; a smoothed cap decision differs";
constexpr auto heldOutFitted =
    "held out; zone decisions and in-between heights not exactly modelled";
constexpr auto heldOutCubic =
    "held out; zone decisions of a font with cubic outlines";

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
                              8364,
                              251,
                              heldOutCubic);

constexpr auto firstFitOnSecondFitFont =
    "unsmoothed; the first fit on a font CoreText gives the second";

EACP_CANVAS_FIRST_FIT_TEST(tFirstFitHelvetica,
                           "Canvas/Fitted/firstFitHelvetica",
                           "hh2/Helvetica",
                           false,
                           3515,
                           211,
                           firstFitOnSecondFitFont);
EACP_CANVAS_FIRST_FIT_TEST(tFirstFitTimes,
                           "Canvas/Fitted/firstFitTimes",
                           "hh2/Times-Roman",
                           false,
                           4743,
                           238,
                           firstFitOnSecondFitFont);
EACP_CANVAS_FIRST_FIT_TEST(tFirstFitMenlo,
                           "Canvas/Fitted/firstFitMenlo",
                           "hh2/Menlo-Regular",
                           false,
                           3278,
                           255,
                           firstFitOnSecondFitFont);
EACP_CANVAS_FIRST_FIT_TEST(tFirstFitGeneva,
                           "Canvas/Fitted/firstFitGeneva",
                           "hh2/Geneva.ttf",
                           false,
                           3977,
                           86,
                           firstFitOnSecondFitFont);

constexpr auto wrongXHeight = "second fit; the x-height goes to 7, CoreText's to 8";

auto tSecondFitHelvetica = nano::test("Canvas/Fitted/secondFitHelvetica") = []
{
    checkSecondFit("Canvas/Fitted/secondFitHelvetica",
                   "Helvetica",
                   {{7, 18, 1},
                    {8, 21, 1},
                    {9, 26, 1},
                    {10, 34, 1},
                    {11, 32, 1},
                    {12, 35, 1},
                    {13, 36, 1},
                    {14, 41, 1},
                    {15, 57, 1},
                    {16, 40, 1},
                    {17, 52, 1},
                    {18, 42, 1}});
};

auto tSecondFitTimes = nano::test("Canvas/Fitted/secondFitTimes") = []
{
    checkSecondFit("Canvas/Fitted/secondFitTimes",
                   "Times-Roman",
                   {{7, 26, 1},
                    {8, 23, 1},
                    {9, 31, 1},
                    {10, 29, 1},
                    {11, 37, 1},
                    {12, 50, 1},
                    {13, 53, 1},
                    {14, 34, 1},
                    {15, 44, 1},
                    {16, 39, 1},
                    {17, 49, 1},
                    {18, 46, 1}});
};

auto tSecondFitMenlo = nano::test("Canvas/Fitted/secondFitMenlo") = []
{
    checkSecondFit("Canvas/Fitted/secondFitMenlo",
                   "Menlo-Regular",
                   {{7, 12, 1},
                    {8, 21, 1},
                    {9, 26, 1},
                    {10, 19, 1},
                    {11, 23, 1},
                    {12, 29, 1},
                    {13, 35, 1},
                    {14, 37, 1},
                    {15, 53, 1},
                    {16, 54, 1},
                    {17, 48, 1},
                    {18, 53, 1}});
};

auto tSecondFitGeneva = nano::test("Canvas/Fitted/secondFitGeneva") = []
{
    checkSecondFit("Canvas/Fitted/secondFitGeneva",
                   "Geneva.ttf",
                   {{7, 21, 1},
                    {8, 27, 1},
                    {9, 22, 1},
                    {10, 24, 1},
                    {11, 27, 1},
                    {12, 36, 1},
                    {13, 631, 243, wrongXHeight},
                    {14, 37, 1},
                    {15, 43, 1},
                    {16, 48, 1},
                    {17, 51, 1},
                    {18, 67, 1}});
};

auto tSmoothedSecondFitHelvetica =
    nano::test("Canvas/Fitted/smoothedSecondFitHelvetica") = []
{
    checkSmoothedFits("Canvas/Fitted/smoothedSecondFitHelvetica",
                      "Helvetica",
                      {14270, 182},
                      {{7, 163, 43, smoothedCurves},
                       {8, 220, 36, smoothedCurves},
                       {9, 147, 10, smoothedCurves},
                       {10, 239, 49, smoothedCurves},
                       {11, 159, 8, smoothedCurves},
                       {12, 280, 38, smoothedCurves},
                       {13, 355, 34, smoothedCurves},
                       {14, 388, 22, smoothedCurves},
                       {15, 409, 21, smoothedCurves},
                       {16, 378, 19, smoothedCurves},
                       {17, 312, 42, smoothedCurves},
                       {18, 355, 41, smoothedCurves}});
};

auto tSmoothedSecondFitTimes =
    nano::test("Canvas/Fitted/smoothedSecondFitTimes") = []
{
    checkSmoothedFits("Canvas/Fitted/smoothedSecondFitTimes",
                      "Times-Roman",
                      {22036, 253},
                      {{7, 206, 36, smoothedCurves},
                       {8, 265, 36, smoothedCurves},
                       {9, 185, 29, smoothedCurves},
                       {10, 191, 37, smoothedCurves},
                       {11, 273, 39, smoothedCurves},
                       {12, 316, 44, smoothedCurves},
                       {13, 373, 31, smoothedCurves},
                       {14, 363, 25, smoothedCurves},
                       {15, 313, 28, smoothedCurves},
                       {16, 425, 29, smoothedCurves},
                       {17, 406, 38, smoothedCurves},
                       {18, 392, 35, smoothedCurves}});
};

auto tSmoothedSecondFitMenlo =
    nano::test("Canvas/Fitted/smoothedSecondFitMenlo") = []
{
    checkSmoothedFits("Canvas/Fitted/smoothedSecondFitMenlo",
                      "Menlo-Regular",
                      {14535, 251},
                      {{7, 169, 4, smoothedCurves},
                       {8, 242, 43, smoothedCurves},
                       {9, 133, 36, smoothedCurves},
                       {10, 182, 39, smoothedCurves},
                       {11, 215, 43, smoothedCurves},
                       {12, 280, 18, smoothedCurves},
                       {13, 299, 45, smoothedCurves},
                       {14, 352, 46, smoothedCurves},
                       {15, 386, 29, smoothedCurves},
                       {16, 467, 50, smoothedCurves},
                       {17, 258, 9, smoothedCurves},
                       {18, 258, 37, smoothedCurves}});
};

auto tSmoothedSecondFitGeneva =
    nano::test("Canvas/Fitted/smoothedSecondFitGeneva") = []
{
    checkSmoothedFits("Canvas/Fitted/smoothedSecondFitGeneva",
                      "Geneva.ttf",
                      {17803, 253},
                      {{7, 176, 5, smoothedCurves},
                       {8, 254, 30, smoothedCurves},
                       {9, 136, 12, smoothedCurves},
                       {10, 201, 13, smoothedCurves},
                       {11, 163, 14, smoothedCurves},
                       {12, 345, 39, smoothedCurves},
                       {13, 2475, 241, wrongXHeight},
                       {14, 393, 19, smoothedCurves},
                       {15, 380, 30, smoothedCurves},
                       {16, 435, 30, smoothedCurves},
                       {17, 309, 20, smoothedCurves},
                       {18, 348, 39, smoothedCurves}});
};
} // namespace CanvasFittedTests
