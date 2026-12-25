#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/Core/Utils/Random.h>

using namespace CanvasTesting;

namespace CanvasComputeTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeCanvas;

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

    auto set = SceneSet {readScenes(*directory / scenesFile),
                         readRecords(*directory / recordsFile)};

    if (set.scenes.empty() || set.records.empty())
        return std::nullopt;

    return set;
}

struct Comparison
{
    int scenes = 0;
    int identical = 0;
    std::string firstDifference;

    // Scenes the CPU canvas draws and the compute canvas does not; none since
    // the compute canvases draw thin lines and gradients.
    int unsupported = 0;
    std::string firstUnsupported;

    void addUnsupported(const Scene& scene)
    {
        if (unsupported++ == 0)
            firstUnsupported = scene.name;
    }

    // Saved clips read back to the CPU because the clip slots ran out.
    int clipSpills = 0;
};

bool drawsGradient(const Scene& scene)
{
    for (const auto& command: scene.commands)
        if (!command.empty() && (command[0] == "linear" || command[0] == "radial"))
            return true;

    return false;
}

enum class SceneKind
{
    alpha,
    color
};

// The first byte where two bitmaps differ, for the report.
std::string firstColorDifference(const Scene& scene,
                                 const Vector<std::uint8_t>& got,
                                 const Vector<std::uint8_t>& expected)
{
    for (auto i = 0; i < got.size(); ++i)
        if (got[i] != expected[i])
            return Strings::format(
                "{} at ({}, {} from the bottom) channel {}: {} instead of {}",
                scene.name,
                i / 4 % scene.width,
                scene.height - 1 - i / 4 / scene.width,
                i % 4,
                (int) got[i],
                (int) expected[i]);

    return {};
}

bool isBasicMode(BlendMode mode)
{
    return mode == BlendMode::normal || mode == BlendMode::copy
           || mode == BlendMode::clear;
}

bool blendsBeyondBasic(const Scene& scene)
{
    auto isBeyondBasic = [](const Vector<std::string>& words)
    {
        return words[0] == "blend"
               && !isBasicMode(
                   blendModeNamed(std::stoi(words[1])).value_or(BlendMode::normal));
    };

    return std::any_of(scene.commands.begin(), scene.commands.end(), isBeyondBasic);
}

// ColorCanvas's bitmap. The compute canvas keeps the alpha of an opaque scene,
// which changes what the modes beyond normal, copy and clear draw, and what layers
// leave in the fourth byte.
std::optional<ColorBitmap> expectedColors(const Scene& scene, const Records& records)
{
    if (blendsBeyondBasic(scene) || usesLayers(scene))
        return replayColor(scene, records, BitmapAlpha::premultiplied);

    return replayColor(scene, records);
}

// Every rgba and opaque scene ColorCanvas replays (every `stride`th of them),
// drawn again on the compute colour canvas: the bytes must be the same.
Comparison compareColorScenes(const SceneSet& set,
                              Backend backend,
                              int stride,
                              const CanvasGPU::CoverageLimits& limits)
{
    auto result = Comparison {};
    auto colorScenes = 0;

    for (const auto& scene: set.scenes)
    {
        if (!isColorFormat(scene.format) || colorScenes++ % stride != 0)
            continue;

        if (scene.width > ComputeCanvas::maxWidth || usesImages(scene))
            continue;

        auto expected = expectedColors(scene, set.records);

        if (!expected)
            continue;

        auto canvas = CanvasGPU::ComputeColorCanvas {
            scene.width, scene.height, backend, limits};

        if (!replayOn(canvas, scene, set.records))
        {
            result.addUnsupported(scene);
            continue;
        }

        auto got = bytesOf(canvas.getBitmap());
        result.clipSpills += canvas.statistics().clipSpills;
        auto wanted = bytesOf(*expected);
        ++result.scenes;

        if (got == wanted)
            ++result.identical;
        else if (result.firstDifference.empty())
            result.firstDifference = firstColorDifference(scene, got, wanted);
    }

    return result;
}

// Every alpha scene eacp-canvas replays (every `stride`th scene), drawn again
// on the compute canvas: the bytes must be the same.
Comparison compareScenes(const SceneSet& set,
                         Backend backend,
                         int stride = 1,
                         SceneKind kind = SceneKind::alpha,
                         const CanvasGPU::CoverageLimits& limits = {})
{
    if (kind == SceneKind::color)
        return compareColorScenes(set, backend, stride, limits);

    auto result = Comparison {};

    for (auto index = 0; index < set.scenes.size(); index += stride)
    {
        const auto& scene = set.scenes[index];
        auto expected = replay(scene, set.records);

        if (!expected || scene.width > ComputeCanvas::maxWidth)
            continue;

        auto canvas = ComputeCanvas {scene.width, scene.height, backend, limits};

        if (!replayOn(canvas, scene, set.records))
        {
            result.addUnsupported(scene);
            continue;
        }

        auto mask = canvas.getMask();
        result.clipSpills += canvas.statistics().clipSpills;
        ++result.scenes;

        if (mask.pixels == expected->pixels)
        {
            ++result.identical;
            continue;
        }

        if (result.firstDifference.empty())
            for (auto i = 0; i < mask.pixels.size(); ++i)
                if (mask.pixels[i] != expected->pixels[i])
                {
                    result.firstDifference = Strings::format(
                        "{} at ({}, {} from the bottom): {} instead of {}",
                        scene.name,
                        i % mask.width,
                        mask.height - 1 - i / mask.width,
                        (int) mask.pixels[i],
                        (int) expected->pixels[i]);
                    break;
                }
    }

    return result;
}

std::string backendName(Backend backend)
{
    return backend == Backend::device ? "device " + ComputeCanvas::deviceName()
                                      : "executor";
}

void reportComparison(const std::string& test,
                      Backend backend,
                      const Comparison& result)
{
    Console::print(Strings::format("[exact] {} on {}: {} scenes, {} identical {}",
                                   test,
                                   backendName(backend),
                                   result.scenes,
                                   result.identical,
                                   result.firstDifference));

    if (result.unsupported > 0)
        Console::print(Strings::format(
            "[skipped scenes] {}: {} the compute canvas does not draw, the first "
            "{}",
            test,
            result.unsupported,
            result.firstUnsupported));
}

bool canRun(const std::string& test, Backend backend)
{
    if (backend == Backend::device && !ComputeCanvas::hasDevice())
    {
        reportSkipped(test, "no GPU adapter");
        return false;
    }

    if (backend == Backend::device)
        CanvasComputeCommon::requireAdapter();

    return true;
}

void checkSet(const std::string& test,
              Backend backend,
              const std::optional<SceneSet>& set,
              const std::string& missing,
              int stride = 1,
              SceneKind kind = SceneKind::alpha,
              int degenerateGradients = 0)
{
    if (!canRun(test, backend))
        return;

    if (!set)
    {
        reportSkipped(test, missing);
        return;
    }

    auto result = compareScenes(*set, backend, stride, kind);
    reportComparison(test, backend, result);
    nano::check(result.scenes > 0, "the set has scenes the compute canvas draws");
    nano::check(
        result.unsupported <= degenerateGradients,
        "the compute canvas draws every scene without a degenerate gradient");
    nano::check(stride > 1 || result.unsupported == degenerateGradients,
                "every degenerate gradient is refused");
    nano::check(result.identical == result.scenes, "every scene is identical");
}

const std::optional<SceneSet>& referenceSet()
{
    static const auto set = loadSet("EACP_CANVAS_REFERENCE_DIR",
                                    EACP_CANVAS_REFERENCE_DIR,
                                    "scenes.txt",
                                    "reference.bin");
    return set;
}

const std::optional<SceneSet>& heldOutSet()
{
    static const auto set = loadSet("EACP_CANVAS_HELDOUT_DIR",
                                    EACP_CANVAS_HELDOUT_DIR,
                                    "heldout2.txt",
                                    "heldout2.bin");
    return set;
}

const std::optional<SceneSet>& glyphHeldOutSet()
{
    static const auto set = loadSet("EACP_CANVAS_HELDOUT_DIR",
                                    EACP_CANVAS_HELDOUT_DIR,
                                    "gheldout2.txt",
                                    "gheldout2.bin");
    return set;
}

constexpr auto noReference =
    "no scenes.txt and reference.bin; set EACP_CANVAS_REFERENCE_DIR";
constexpr auto noHeldOut =
    "no heldout2.txt and heldout2.bin; set EACP_CANVAS_HELDOUT_DIR";
constexpr auto noGlyphHeldOut =
    "no gheldout2.txt and gheldout2.bin; set EACP_CANVAS_HELDOUT_DIR";

// Paths of every kind the general route sees: self-crossing polygons reaching
// past the bitmap, axis-aligned and nearly axis-aligned edges, curves, both
// rules, clips, and coordinates on and just off the 1/4096 grid.
Vector<Scene> randomScenes(int count, unsigned seed)
{
    auto random = Random {seed};
    auto scenes = Vector<Scene> {};

    auto text = [](double v) { return Strings::format("{}", v); };

    for (auto index = 0; index < count; ++index)
    {
        auto& scene = scenes.create();
        auto wide = random.get(0, 19) == 0;
        scene.name = Strings::format("random/{}", index);
        scene.width =
            wide ? random.get(1000, ComputeCanvas::maxWidth) : random.get(4, 200);
        scene.height = wide ? random.get(4, 40) : random.get(4, 200);
        scene.format = "alpha";

        auto coordinate = [&](int extent)
        {
            switch (random.get(0, 3))
            {
                case 0:
                    return (double) random.get(-2, extent + 2);
                case 1:
                    return random.get(0, extent * 4096) / 4096.0
                           + random.get(-1, 1) / 8192.0;
                default:
                    return random.get(-0.2 * extent, 1.2 * extent);
            }
        };

        for (auto fill = random.get(1, 4); fill > 0; --fill)
        {
            for (auto contour = random.get(1, 3); contour > 0; --contour)
            {
                auto x = coordinate(scene.width);
                auto y = coordinate(scene.height);
                scene.commands.add({"m", text(x), text(y)});

                for (auto vertex = random.get(2, 24); vertex > 0; --vertex)
                {
                    auto kind = random.get(0, 9);
                    auto nx = coordinate(scene.width);
                    auto ny = coordinate(scene.height);

                    if (kind == 0)
                        nx = x;
                    else if (kind == 1)
                        ny = y;

                    if (kind == 2)
                        scene.commands.add({"q",
                                            text(coordinate(scene.width)),
                                            text(coordinate(scene.height)),
                                            text(nx),
                                            text(ny)});
                    else if (kind == 3)
                        scene.commands.add({"c",
                                            text(coordinate(scene.width)),
                                            text(coordinate(scene.height)),
                                            text(coordinate(scene.width)),
                                            text(coordinate(scene.height)),
                                            text(nx),
                                            text(ny)});
                    else
                        scene.commands.add({"l", text(nx), text(ny)});

                    x = nx;
                    y = ny;
                }

                scene.commands.add({"z"});
            }

            auto ops = Vector<std::string> {"fill", "eofill", "fill", "clip"};
            scene.commands.add({ops[random.get(0, 3)]});
        }
    }

    return scenes;
}

void checkRandomShapes(const std::string& test, Backend backend, int count = 60)
{
    if (!canRun(test, backend))
        return;

    auto set = SceneSet {randomScenes(count, 20261222u), {}};
    auto result = compareScenes(set, backend);
    reportComparison(test, backend, result);
    nano::check(result.scenes == count, "every random scene is drawn");
    nano::check(result.identical == result.scenes, "every scene is identical");
}

auto tExecutorRandom = nano::test("Canvas/Compute/executorRandomShapes") = []
{ checkRandomShapes("Canvas/Compute/executorRandomShapes", Backend::executor); };

auto tDeviceRandom = nano::test("Canvas/Compute/deviceRandomShapes") = []
{ checkRandomShapes("Canvas/Compute/deviceRandomShapes", Backend::device); };

auto tExecutorReference = nano::test("Canvas/Compute/executorReference") = []
{
    checkSet("Canvas/Compute/executorReference",
             Backend::executor,
             referenceSet(),
             noReference);
};

auto tDeviceReference = nano::test("Canvas/Compute/deviceReference") = []
{
    checkSet("Canvas/Compute/deviceReference",
             Backend::device,
             referenceSet(),
             noReference);
};

auto tExecutorHeldOut = nano::test("Canvas/Compute/executorHeldOut") = []
{
    checkSet("Canvas/Compute/executorHeldOut",
             Backend::executor,
             heldOutSet(),
             noHeldOut);
};

auto tDeviceHeldOut = nano::test("Canvas/Compute/deviceHeldOut") = []
{
    checkSet(
        "Canvas/Compute/deviceHeldOut", Backend::device, heldOutSet(), noHeldOut);
};

auto tDeviceGlyphHeldOut = nano::test("Canvas/Compute/deviceGlyphHeldOut") = []
{
    checkSet("Canvas/Compute/deviceGlyphHeldOut",
             Backend::device,
             glyphHeldOutSet(),
             noGlyphHeldOut);
};

// The quick set: a sample of the cases above, for every run.
auto tQuickExecutorRandom =
    nano::test("Canvas/Compute/quick/executorRandomShapes") = []
{
    checkRandomShapes(
        "Canvas/Compute/quick/executorRandomShapes", Backend::executor, 8);
};

auto tQuickExecutorReference =
    nano::test("Canvas/Compute/quick/executorReference") = []
{
    checkSet("Canvas/Compute/quick/executorReference",
             Backend::executor,
             referenceSet(),
             noReference,
             8);
};

auto tQuickDeviceHeldOut = nano::test("Canvas/Compute/quick/deviceHeldOut") = []
{
    checkSet("Canvas/Compute/quick/deviceHeldOut",
             Backend::device,
             heldOutSet(),
             noHeldOut,
             4);
};

auto tQuickDeviceGlyphHeldOut =
    nano::test("Canvas/Compute/quick/deviceGlyphHeldOut") = []
{
    checkSet("Canvas/Compute/quick/deviceGlyphHeldOut",
             Backend::device,
             glyphHeldOutSet(),
             noGlyphHeldOut,
             4);
};

const std::optional<SceneSet>& colorFittedSet()
{
    static const auto set = loadSet("EACP_CANVAS_HELDOUT_DIR",
                                    EACP_CANVAS_HELDOUT_DIR,
                                    "c-fitted2.txt",
                                    "c-fitted2.bin");
    return set;
}

const std::optional<SceneSet>& colorHeldOutSet()
{
    static const auto set = loadSet("EACP_CANVAS_HELDOUT_DIR",
                                    EACP_CANVAS_HELDOUT_DIR,
                                    "c-heldout2.txt",
                                    "c-heldout2.bin");
    return set;
}

constexpr auto noColorFitted =
    "no c-fitted2.txt and c-fitted2.bin; set EACP_CANVAS_HELDOUT_DIR";
constexpr auto noColorHeldOut =
    "no c-heldout2.txt and c-heldout2.bin; set EACP_CANVAS_HELDOUT_DIR";

// Many overlapping fills of translucent and opaque colours in one batch, where
// their order matters: normal, copy and clear, global alpha, box, rect and
// general clips under save and restore, fillRect, both formats. With `every`,
// in all 28 blend modes, with thin and wide strokes and gradients.
enum class RandomBlends
{
    basic,
    every
};

Vector<Scene> randomColorScenes(int count,
                                unsigned seed,
                                RandomBlends blends = RandomBlends::basic)
{
    auto isEvery = blends == RandomBlends::every;
    auto random = Random {seed};
    auto scenes = Vector<Scene> {};
    auto text = [](double v) { return Strings::format("{}", v); };

    for (auto index = 0; index < count; ++index)
    {
        auto& scene = scenes.create();
        scene.name = Strings::format("randomColor/{}", index);
        scene.width = random.get(4, 160);
        scene.height = random.get(4, 160);
        scene.format = random.get(0, 3) == 0 ? "opaque" : "rgba";

        auto x = [&] { return random.get(-0.2, 1.2) * scene.width; };
        auto y = [&] { return random.get(-0.2, 1.2) * scene.height; };
        auto unit = [&]
        { return random.get(0, 4) == 0 ? 1.0 : random.get(0.0, 1.0); };
        auto rectWords = [&](const std::string& command) -> Vector<std::string>
        {
            auto onGrid = random.get(0, 2) == 0;
            auto snap = [&](double v) { return onGrid ? std::round(v) : v; };
            return {command,
                    text(snap(x())),
                    text(snap(y())),
                    text(snap(random.get(0.0, 0.9) * scene.width)),
                    text(snap(random.get(0.0, 0.9) * scene.height))};
        };
        auto gradientWords = [&]
        {
            auto isLinear = random.get(0, 1) == 0;
            auto words = Vector<std::string> {isLinear ? "linear" : "radial"};
            auto addNumber = [&](double v) { words.add(text(v)); };

            if (isLinear)
            {
                for (auto end = 0; end < 2; ++end)
                {
                    addNumber(x());
                    addNumber(y());
                }
            }
            else
            {
                auto centreX = x();
                auto centreY = y();
                addNumber(centreX);
                addNumber(centreY);
                addNumber(random.get(0.0, 0.2) * scene.width);
                addNumber(centreX);
                addNumber(centreY);
                addNumber(random.get(0.4, 1.0) * scene.width);
            }

            words.add(std::to_string(random.get(0, 3)));
            words.add("3");

            for (auto location: {0.0, random.get(0.1, 0.9), 1.0})
            {
                addNumber(location);

                for (auto part = 0; part < 4; ++part)
                    addNumber(unit());
            }

            return words;
        };
        auto depth = 0;

        for (auto step = random.get(20, 60); step > 0; --step)
        {
            auto kind = random.get(0, 15);

            if (isEvery && random.get(0, 3) == 0)
                scene.commands.add({"blend", std::to_string(random.get(0, 27))});

            if (isEvery && kind == 10)
            {
                scene.commands.add({"width", text(random.get(0.1, 3.0))});
                scene.commands.add({"strokecolor",
                                    text(unit()),
                                    text(unit()),
                                    text(unit()),
                                    text(unit())});
                scene.commands.add({"m", text(x()), text(y())});
                scene.commands.add(
                    {"q", text(x()), text(y()), text(x()), text(y())});
                scene.commands.add({"l", text(x()), text(y())});
                scene.commands.add({"stroke"});
            }
            else if (isEvery && kind == 11)
                scene.commands.add(gradientWords());
            else if (kind <= 2)
                scene.commands.add({"fillcolor",
                                    text(unit()),
                                    text(unit()),
                                    text(unit()),
                                    text(random.get(0, 2) == 0 ? 1.0 : unit())});
            else if (kind == 3)
                scene.commands.add({"alpha", text(unit())});
            else if (kind == 4)
            {
                auto modes = Vector<std::string> {"0", "0", "0", "16", "17"};
                scene.commands.add({"blend", modes[random.get(0, 4)]});
            }
            else if (kind == 5)
            {
                scene.commands.add({"save"});
                ++depth;
            }
            else if (kind == 6 && depth > 0)
            {
                scene.commands.add({"restore"});
                --depth;
            }
            else if (kind == 7)
            {
                scene.commands.add(
                    rectWords(random.get(0, 2) == 0 ? "ellipse" : "rect"));
                scene.commands.add({random.get(0, 1) == 0 ? "clip" : "eoclip"});
            }
            else if (kind == 8)
                scene.commands.add(rectWords("fillrect"));
            else if (kind == 9)
            {
                scene.commands.add(rectWords("rect"));
                scene.commands.add({"fill"});
            }
            else
            {
                scene.commands.add({"m", text(x()), text(y())});

                for (auto vertex = random.get(2, 8); vertex > 0; --vertex)
                    if (random.get(0, 3) == 0)
                        scene.commands.add(
                            {"q", text(x()), text(y()), text(x()), text(y())});
                    else
                        scene.commands.add({"l", text(x()), text(y())});

                scene.commands.add({"z"});
                scene.commands.add({random.get(0, 2) == 0 ? "eofill" : "fill"});
            }
        }
    }

    return scenes;
}

void checkRandomColors(const std::string& test, Backend backend, int count)
{
    if (!canRun(test, backend))
        return;

    auto set = SceneSet {randomColorScenes(count, 20261224u), {}};
    auto result = compareScenes(set, backend, 1, SceneKind::color);
    reportComparison(test, backend, result);
    nano::check(result.scenes == count, "every random scene is drawn");
    nano::check(result.identical == result.scenes, "every scene is identical");
}

auto tExecutorRandomColors = nano::test("Canvas/Compute/executorRandomColors") = []
{ checkRandomColors("Canvas/Compute/executorRandomColors", Backend::executor, 60); };

auto tDeviceRandomColors = nano::test("Canvas/Compute/deviceRandomColors") = []
{ checkRandomColors("Canvas/Compute/deviceRandomColors", Backend::device, 200); };

void checkRandomBlends(const std::string& test, Backend backend, int count)
{
    if (!canRun(test, backend))
        return;

    auto set =
        SceneSet {randomColorScenes(count, 20261225u, RandomBlends::every), {}};
    auto result = compareScenes(set, backend, 1, SceneKind::color);
    reportComparison(test, backend, result);
    nano::check(result.scenes == count, "every random scene is drawn");
    nano::check(result.identical == result.scenes, "every scene is identical");
}

auto tExecutorRandomBlends = nano::test("Canvas/Compute/executorRandomBlends") = []
{ checkRandomBlends("Canvas/Compute/executorRandomBlends", Backend::executor, 60); };

auto tDeviceRandomBlends = nano::test("Canvas/Compute/deviceRandomBlends") = []
{ checkRandomBlends("Canvas/Compute/deviceRandomBlends", Backend::device, 400); };

auto tQuickExecutorRandomBlends =
    nano::test("Canvas/Compute/quick/executorRandomBlends") = []
{
    checkRandomBlends(
        "Canvas/Compute/quick/executorRandomBlends", Backend::executor, 8);
};

auto tQuickDeviceRandomBlends =
    nano::test("Canvas/Compute/quick/deviceRandomBlends") = []
{
    checkRandomBlends(
        "Canvas/Compute/quick/deviceRandomBlends", Backend::device, 40);
};

constexpr int rectangleCanvasSize = 24;
constexpr int rectangleScenesPerRoute = 7;

// Rectangles as fillRect and as paths: fractional on all four sides, thinner than
// a pixel within one or across two, within 1/256 pixel of whole sides, and over
// every side of the canvas; bare, inside a fractional rect clip, that clip with a
// shadow, and inside an ellipse; in a blend mode of each paint kernel.
Vector<Scene> rectangleScenes()
{
    using Side = std::array<double, 2>;
    constexpr auto sides = std::array {Side {3.3, 14.45},
                                       Side {5.2, 0.35},
                                       Side {7.8, 0.4},
                                       Side {9.0, 0.003},
                                       Side {4.998, 5.996},
                                       Side {-2.6, 8.15},
                                       Side {17.7, 11.9},
                                       Side {-1.5, 27.25},
                                       Side {-0.4, 0.9},
                                       Side {23.6, 0.7}};
    auto scenes = Vector<Scene> {};
    auto text = [](double v) { return Strings::format("{}", v); };
    auto words = [&](const char* command, const Side& across, const Side& up)
    {
        return Vector<std::string> {
            command, text(across[0]), text(up[0]), text(across[1]), text(up[1])};
    };

    auto addScene = [&](const char* route, const char* blend, int clip)
    {
        auto& scene = scenes.create();
        scene.name = Strings::format("rectangles/{}/{}/{}", route, blend, clip);
        scene.width = rectangleCanvasSize;
        scene.height = rectangleCanvasSize;
        scene.format = "rgba";

        auto clipTo = [&](const char* shape)
        {
            scene.commands.add(words(shape, {2.35, 17.3}, {4.6, 16.85}));
            scene.commands.add({"clip"});
        };

        if (clip == 1 || clip == 2)
            clipTo("rect");
        else if (clip == 3)
            clipTo("ellipse");

        if (clip == 2)
            scene.commands.add(
                {"shadow", "2", "-1", "0", "0.1", "0.2", "0.6", "0.7"});

        scene.commands.add({"blend", blend});
        auto isPath = std::string_view {route} == "rect";
        auto shade = 0;

        for (const auto& across: sides)
            for (const auto& up: sides)
            {
                auto red = 0.1 * (shade++ % 10);
                scene.commands.add({"fillcolor", text(red), "0.6", "0.3", "0.55"});
                scene.commands.add(words(route, across, up));

                if (isPath)
                    scene.commands.add({"fill"});
            }
    };

    for (auto route: {"fillrect", "rect"})
    {
        for (auto clip = 0; clip < 4; ++clip)
            addScene(route, "0", clip);

        for (auto blend: {"16", "1", "27"})
            addScene(route, blend, 1);
    }

    return scenes;
}

void checkRectangles(const std::string& test, Backend backend)
{
    if (!canRun(test, backend))
        return;

    auto set = SceneSet {rectangleScenes(), {}};
    auto result = compareScenes(set, backend, 1, SceneKind::color);
    reportComparison(test, backend, result);
    nano::check(result.scenes == 2 * rectangleScenesPerRoute,
                "every rectangle scene is drawn");
    nano::check(result.identical == result.scenes, "every scene is identical");
}

auto tQuickExecutorRectangles =
    nano::test("Canvas/Compute/quick/executorRectangles") = []
{ checkRectangles("Canvas/Compute/quick/executorRectangles", Backend::executor); };

auto tQuickDeviceRectangles =
    nano::test("Canvas/Compute/quick/deviceRectangles") = []
{ checkRectangles("Canvas/Compute/quick/deviceRectangles", Backend::device); };

void checkColorRecordings(const std::string& test,
                          Backend backend,
                          const Vector<std::string>& names,
                          int stride,
                          int degenerateGradients = 0)
{
    if (!canRun(test, backend))
        return;

    for (const auto& file: names)
    {
        auto set = loadSet("EACP_CANVAS_HELDOUT_DIR",
                           EACP_CANVAS_HELDOUT_DIR,
                           file + ".txt",
                           file + ".bin");
        checkSet(test,
                 backend,
                 set,
                 "no " + file + ".txt and " + file
                     + ".bin; set EACP_CANVAS_HELDOUT_DIR",
                 stride,
                 SceneKind::color,
                 degenerateGradients);
    }
}

// The scenes of the blend recordings in every mode beyond the basic three.
void checkBlendScenes(const std::string& test, Backend backend, int stride = 1)
{
    checkColorRecordings(test,
                         backend,
                         {"b1-probe2",
                          "b1-heldout1",
                          "b2-probe1",
                          "b2-heldout1",
                          "b3-probe1",
                          "b3-heldout1"},
                         stride);
}

void checkLayerScenes(const std::string& test, Backend backend, int stride = 1)
{
    checkColorRecordings(test, backend, {"l1-probe1", "l1-heldout2"}, stride);
}

auto tExecutorLayerScenes = nano::test("Canvas/Compute/executorLayerScenes") = []
{ checkLayerScenes("Canvas/Compute/executorLayerScenes", Backend::executor); };

auto tDeviceLayerScenes = nano::test("Canvas/Compute/deviceLayerScenes") = []
{ checkLayerScenes("Canvas/Compute/deviceLayerScenes", Backend::device); };

auto tQuickExecutorLayerScenes =
    nano::test("Canvas/Compute/quick/executorLayerScenes") = []
{
    checkLayerScenes(
        "Canvas/Compute/quick/executorLayerScenes", Backend::executor, 64);
};

auto tQuickDeviceLayerScenes =
    nano::test("Canvas/Compute/quick/deviceLayerScenes") = []
{ checkLayerScenes("Canvas/Compute/quick/deviceLayerScenes", Backend::device, 8); };

void checkShadowScenes(const std::string& test, Backend backend, int stride = 1)
{
    // Radial gradients whose circles all but touch, which need RadialField::at.
    constexpr auto degenerateInProbe = 5;
    constexpr auto degenerateInHeldOut = 10;

    checkColorRecordings(test, backend, {"s1-probe1", "s1-heldout1"}, stride);
    checkColorRecordings(test, backend, {"s2-probe1"}, stride, degenerateInProbe);
    checkColorRecordings(
        test, backend, {"s2-heldout1"}, stride, degenerateInHeldOut);
}

auto tExecutorShadowScenes = nano::test("Canvas/Compute/executorShadowScenes") = []
{ checkShadowScenes("Canvas/Compute/executorShadowScenes", Backend::executor); };

auto tDeviceShadowScenes = nano::test("Canvas/Compute/deviceShadowScenes") = []
{ checkShadowScenes("Canvas/Compute/deviceShadowScenes", Backend::device); };

auto tQuickExecutorShadowScenes =
    nano::test("Canvas/Compute/quick/executorShadowScenes") = []
{
    checkShadowScenes(
        "Canvas/Compute/quick/executorShadowScenes", Backend::executor, 301);
};

auto tQuickDeviceShadowScenes =
    nano::test("Canvas/Compute/quick/deviceShadowScenes") = []
{
    checkShadowScenes(
        "Canvas/Compute/quick/deviceShadowScenes", Backend::device, 29);
};

auto tExecutorBlendScenes = nano::test("Canvas/Compute/executorBlendScenes") = []
{ checkBlendScenes("Canvas/Compute/executorBlendScenes", Backend::executor); };

auto tDeviceBlendScenes = nano::test("Canvas/Compute/deviceBlendScenes") = []
{ checkBlendScenes("Canvas/Compute/deviceBlendScenes", Backend::device); };

auto tQuickExecutorBlendScenes =
    nano::test("Canvas/Compute/quick/executorBlendScenes") = []
{
    checkBlendScenes(
        "Canvas/Compute/quick/executorBlendScenes", Backend::executor, 47);
};

auto tQuickDeviceBlendScenes =
    nano::test("Canvas/Compute/quick/deviceBlendScenes") = []
{ checkBlendScenes("Canvas/Compute/quick/deviceBlendScenes", Backend::device, 11); };

auto tExecutorColorReference =
    nano::test("Canvas/Compute/executorColorReference") = []
{
    checkSet("Canvas/Compute/executorColorReference",
             Backend::executor,
             referenceSet(),
             noReference,
             1,
             SceneKind::color);
};

auto tDeviceColorReference = nano::test("Canvas/Compute/deviceColorReference") = []
{
    checkSet("Canvas/Compute/deviceColorReference",
             Backend::device,
             referenceSet(),
             noReference,
             1,
             SceneKind::color);
};

auto tDeviceColorFitted = nano::test("Canvas/Compute/deviceColorFitted") = []
{
    checkSet("Canvas/Compute/deviceColorFitted",
             Backend::device,
             colorFittedSet(),
             noColorFitted,
             1,
             SceneKind::color);
};

auto tExecutorColorHeldOut = nano::test("Canvas/Compute/executorColorHeldOut") = []
{
    checkSet("Canvas/Compute/executorColorHeldOut",
             Backend::executor,
             colorHeldOutSet(),
             noColorHeldOut,
             1,
             SceneKind::color);
};

auto tDeviceColorHeldOut = nano::test("Canvas/Compute/deviceColorHeldOut") = []
{
    checkSet("Canvas/Compute/deviceColorHeldOut",
             Backend::device,
             colorHeldOutSet(),
             noColorHeldOut,
             1,
             SceneKind::color);
};

auto tQuickExecutorRandomColors =
    nano::test("Canvas/Compute/quick/executorRandomColors") = []
{
    checkRandomColors(
        "Canvas/Compute/quick/executorRandomColors", Backend::executor, 6);
};

auto tQuickDeviceRandomColors =
    nano::test("Canvas/Compute/quick/deviceRandomColors") = []
{
    checkRandomColors(
        "Canvas/Compute/quick/deviceRandomColors", Backend::device, 40);
};

auto tQuickDeviceColorReference =
    nano::test("Canvas/Compute/quick/deviceColorReference") = []
{
    checkSet("Canvas/Compute/quick/deviceColorReference",
             Backend::device,
             referenceSet(),
             noReference,
             2,
             SceneKind::color);
};

auto tQuickDeviceColorFitted =
    nano::test("Canvas/Compute/quick/deviceColorFitted") = []
{
    checkSet("Canvas/Compute/quick/deviceColorFitted",
             Backend::device,
             colorFittedSet(),
             noColorFitted,
             12,
             SceneKind::color);
};

auto tQuickDeviceColorHeldOut =
    nano::test("Canvas/Compute/quick/deviceColorHeldOut") = []
{
    checkSet("Canvas/Compute/quick/deviceColorHeldOut",
             Backend::device,
             colorHeldOutSet(),
             noColorHeldOut,
             8,
             SceneKind::color);
};

const std::optional<SceneSet>& strokeHeldOutSet()
{
    static const auto set = loadSet("EACP_CANVAS_HELDOUT_DIR",
                                    EACP_CANVAS_HELDOUT_DIR,
                                    "s-heldout2.txt",
                                    "s-heldout2.bin");
    return set;
}

constexpr auto noStrokeHeldOut =
    "no s-heldout2.txt and s-heldout2.bin; set EACP_CANVAS_HELDOUT_DIR";

auto tExecutorStrokeHeldOut = nano::test("Canvas/Compute/executorStrokeHeldOut") = []
{
    checkSet("Canvas/Compute/executorStrokeHeldOut",
             Backend::executor,
             strokeHeldOutSet(),
             noStrokeHeldOut);
};

auto tDeviceStrokeHeldOut = nano::test("Canvas/Compute/deviceStrokeHeldOut") = []
{
    checkSet("Canvas/Compute/deviceStrokeHeldOut",
             Backend::device,
             strokeHeldOutSet(),
             noStrokeHeldOut);
};

auto tDeviceColorStrokeHeldOut =
    nano::test("Canvas/Compute/deviceColorStrokeHeldOut") = []
{
    checkSet("Canvas/Compute/deviceColorStrokeHeldOut",
             Backend::device,
             strokeHeldOutSet(),
             noStrokeHeldOut,
             1,
             SceneKind::color);
};

auto tQuickDeviceStrokeHeldOut =
    nano::test("Canvas/Compute/quick/deviceStrokeHeldOut") = []
{
    checkSet("Canvas/Compute/quick/deviceStrokeHeldOut",
             Backend::device,
             strokeHeldOutSet(),
             noStrokeHeldOut,
             4);
};

auto tQuickDeviceColorStrokeHeldOut =
    nano::test("Canvas/Compute/quick/deviceColorStrokeHeldOut") = []
{
    checkSet("Canvas/Compute/quick/deviceColorStrokeHeldOut",
             Backend::device,
             strokeHeldOutSet(),
             noStrokeHeldOut,
             2,
             SceneKind::color);
};

const std::optional<SceneSet>& gradientHeldOutSet()
{
    static const auto set = loadSet("EACP_CANVAS_HELDOUT_DIR",
                                    EACP_CANVAS_HELDOUT_DIR,
                                    "g2-heldout4.txt",
                                    "g2-heldout4.bin");
    return set;
}

// ComputeColorCanvas draws every gradient of the set, each scene identical to
// ColorCanvas's.
void checkGradientScenes(const std::string& test, Backend backend, int stride)
{
    if (!canRun(test, backend))
        return;

    const auto& set = gradientHeldOutSet();

    if (!set)
    {
        reportSkipped(test,
                      "no g2-heldout4.txt and g2-heldout4.bin; set "
                      "EACP_CANVAS_HELDOUT_DIR");
        return;
    }

    auto gradientScenes = 0;
    auto colorScenes = 0;

    for (const auto& scene: set->scenes)
        if (isColorFormat(scene.format) && colorScenes++ % stride == 0
            && drawsGradient(scene) && scene.width <= ComputeCanvas::maxWidth)
            ++gradientScenes;

    auto result = compareScenes(*set, backend, stride, SceneKind::color);
    reportComparison(test, backend, result);
    nano::check(gradientScenes > 0, "the set has gradient scenes");
    nano::check(result.unsupported == 0, "every gradient scene is drawn");
    nano::check(result.identical == result.scenes, "every scene is identical");
}

auto tQuickExecutorGradientScenes =
    nano::test("Canvas/Compute/quick/executorGradientScenes") = []
{
    checkGradientScenes(
        "Canvas/Compute/quick/executorGradientScenes", Backend::executor, 16);
};

auto tQuickDeviceGradientScenes =
    nano::test("Canvas/Compute/quick/deviceGradientScenes") = []
{
    checkGradientScenes(
        "Canvas/Compute/quick/deviceGradientScenes", Backend::device, 4);
};

auto tDeviceGradientScenes = nano::test("Canvas/Compute/deviceGradientScenes") = []
{ checkGradientScenes("Canvas/Compute/deviceGradientScenes", Backend::device, 1); };

// The gradient scenes of every recording with gradients in the modes beyond
// the basic three, and of those under clips: none may be left out.
void checkBlendGradients(const std::string& test, Backend backend, int stride)
{
    if (!canRun(test, backend))
        return;

    for (const auto* name: {"b1-gradprobe-modes",
                            "b1-gradprobe-outliers",
                            "b1-gradprobe-src",
                            "b1-probe1",
                            "b1-probe2",
                            "b1-heldout1",
                            "b2-probe1",
                            "b2-heldout1",
                            "b3-probe1",
                            "b3-heldout1",
                            "g3-clips1"})
    {
        auto file = std::string {name};
        auto recording = loadSet("EACP_CANVAS_HELDOUT_DIR",
                                 EACP_CANVAS_HELDOUT_DIR,
                                 file + ".txt",
                                 file + ".bin");

        if (!recording)
        {
            reportSkipped(test,
                          "no " + file + ".txt and " + file
                              + ".bin; set EACP_CANVAS_HELDOUT_DIR");
            continue;
        }

        auto gradients = SceneSet {{}, std::move(recording->records)};
        auto found = 0;

        for (const auto& scene: recording->scenes)
            if (drawsGradient(scene) && found++ % stride == 0)
                gradients.scenes.add(scene);

        auto result = compareScenes(gradients, backend, 1, SceneKind::color);
        reportComparison(test + " " + file, backend, result);
        nano::check(found > 0, "the recording has gradient scenes");
        nano::check(result.scenes == gradients.scenes.size(),
                    "every gradient scene is drawn");
        nano::check(result.identical == result.scenes, "every scene is identical");
    }
}

auto tExecutorBlendGradients =
    nano::test("Canvas/Compute/executorBlendGradients") = []
{
    checkBlendGradients(
        "Canvas/Compute/executorBlendGradients", Backend::executor, 1);
};

auto tDeviceBlendGradients = nano::test("Canvas/Compute/deviceBlendGradients") = []
{ checkBlendGradients("Canvas/Compute/deviceBlendGradients", Backend::device, 1); };

auto tQuickExecutorBlendGradients =
    nano::test("Canvas/Compute/quick/executorBlendGradients") = []
{
    checkBlendGradients(
        "Canvas/Compute/quick/executorBlendGradients", Backend::executor, 16);
};

auto tQuickDeviceBlendGradients =
    nano::test("Canvas/Compute/quick/deviceBlendGradients") = []
{
    checkBlendGradients(
        "Canvas/Compute/quick/deviceBlendGradients", Backend::device, 4);
};

constexpr int nestedWidth = 48;
constexpr int nestedHeight = 40;

// Saves nested up to 12 deep, each level clipped again by a rect on or off
// the pixel grid, an ellipse or a polygon, with fills, fillRects and colour
// changes between them, and restores in any order: clip slots shared, written
// in place, freed and, when few, read back to the CPU.
Vector<Scene> randomNestedClipScenes(int count, unsigned seed, bool color)
{
    auto random = Random {seed};
    auto scenes = Vector<Scene> {};
    auto text = [](double v) { return Strings::format("{}", v); };

    for (auto index = 0; index < count; ++index)
    {
        auto& scene = scenes.create();
        scene.name = Strings::format("nestedClips/{}", index);
        scene.width = nestedWidth;
        scene.height = nestedHeight;
        scene.format = color ? "rgba" : "alpha";

        auto x = [&] { return random.get(-0.1, 1.0) * nestedWidth; };
        auto y = [&] { return random.get(-0.1, 1.0) * nestedHeight; };
        auto rectWords = [&](const std::string& command) -> Vector<std::string>
        {
            auto onGrid = random.get(0, 1) == 0;
            auto snap = [&](double v) { return onGrid ? std::round(v) : v; };
            return {command,
                    text(snap(x())),
                    text(snap(y())),
                    text(snap(random.get(0.3, 0.9) * nestedWidth)),
                    text(snap(random.get(0.3, 0.9) * nestedHeight))};
        };
        auto shape = [&]
        {
            auto kind = random.get(0, 2);

            if (kind == 0)
                scene.commands.add(rectWords("rect"));
            else if (kind == 1)
                scene.commands.add(rectWords("ellipse"));
            else
            {
                scene.commands.add({"m", text(x()), text(y())});

                for (auto vertex = random.get(2, 6); vertex > 0; --vertex)
                    scene.commands.add({"l", text(x()), text(y())});

                scene.commands.add({"z"});
            }
        };
        auto depth = 0;

        for (auto step = random.get(30, 90); step > 0; --step)
        {
            auto kind = random.get(0, 9);

            if (kind <= 1 && depth < 12)
            {
                scene.commands.add({"save"});
                ++depth;
            }
            else if (kind == 2 && depth > 0)
            {
                scene.commands.add({"restore"});
                --depth;
            }
            else if (kind <= 4)
            {
                shape();
                scene.commands.add({random.get(0, 3) == 0 ? "eoclip" : "clip"});
            }
            else if (kind == 5 && color)
                scene.commands.add({"fillcolor",
                                    text(random.get(0.0, 1.0)),
                                    text(random.get(0.0, 1.0)),
                                    text(random.get(0.0, 1.0)),
                                    text(random.get(0.2, 1.0))});
            else if (kind == 6)
                scene.commands.add(rectWords("fillrect"));
            else
            {
                shape();
                scene.commands.add({"fill"});
            }
        }
    }

    return scenes;
}

// The nested clips with room for 1, 2, 3 and the default clip slots.
void checkNestedClips(const std::string& test,
                      Backend backend,
                      SceneKind kind,
                      int count)
{
    if (!canRun(test, backend))
        return;

    auto color = kind == SceneKind::color;
    auto set = SceneSet {randomNestedClipScenes(count, 20261225u, color), {}};
    auto spills = 0;

    for (auto slots: {1, 2, 3, 0})
    {
        auto limits = CanvasGPU::CoverageLimits {};

        if (slots > 0)
            limits.clipSlotWords = slots * nestedWidth * nestedHeight;

        auto result = compareScenes(set, backend, 1, kind, limits);
        reportComparison(Strings::format("{} with {} slots",
                                         test,
                                         slots > 0 ? std::to_string(slots)
                                                   : std::string {"default"}),
                         backend,
                         result);
        Console::print(
            Strings::format("  {} saved clips read back", result.clipSpills));
        nano::check(result.scenes == count, "every nested scene is drawn");
        nano::check(result.identical == result.scenes, "every scene is identical");

        if (slots > 0)
            spills += result.clipSpills;
        else
            nano::check(result.clipSpills == 0, "the default slots do not run out");
    }

    nano::check(spills > 0, "few slots read saved clips back");
}

auto tExecutorNestedClips = nano::test("Canvas/Compute/executorNestedClips") = []
{
    checkNestedClips("Canvas/Compute/executorNestedClips",
                     Backend::executor,
                     SceneKind::alpha,
                     40);
    checkNestedClips("Canvas/Compute/executorNestedClips",
                     Backend::executor,
                     SceneKind::color,
                     40);
};

auto tDeviceNestedClips = nano::test("Canvas/Compute/deviceNestedClips") = []
{
    checkNestedClips(
        "Canvas/Compute/deviceNestedClips", Backend::device, SceneKind::alpha, 200);
    checkNestedClips(
        "Canvas/Compute/deviceNestedClips", Backend::device, SceneKind::color, 200);
};

auto tQuickExecutorNestedClips =
    nano::test("Canvas/Compute/quick/executorNestedClips") = []
{
    checkNestedClips("Canvas/Compute/quick/executorNestedClips",
                     Backend::executor,
                     SceneKind::color,
                     6);
};

auto tQuickDeviceNestedClips =
    nano::test("Canvas/Compute/quick/deviceNestedClips") = []
{
    checkNestedClips("Canvas/Compute/quick/deviceNestedClips",
                     Backend::device,
                     SceneKind::color,
                     40);
};
} // namespace CanvasComputeTests
