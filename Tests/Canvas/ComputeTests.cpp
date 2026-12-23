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
};

// Every scene eacp-canvas replays (every `stride`th), drawn again on the
// compute canvas: the bytes must be the same.
Comparison compareScenes(const SceneSet& set, Backend backend, int stride = 1)
{
    auto result = Comparison {};

    for (auto index = 0; index < set.scenes.size(); index += stride)
    {
        const auto& scene = set.scenes[index];
        auto expected = replay(scene, set.records);

        if (!expected || scene.width > ComputeCanvas::maxWidth)
            continue;

        auto canvas = ComputeCanvas {scene.width, scene.height, backend};
        replayOn(canvas, scene, set.records);
        auto mask = canvas.getMask();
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
              int stride = 1)
{
    if (!canRun(test, backend))
        return;

    if (!set)
    {
        reportSkipped(test, missing);
        return;
    }

    auto result = compareScenes(*set, backend, stride);
    Console::print(Strings::format("[exact] {} on {}: {} scenes, {} identical {}",
                                   test,
                                   backendName(backend),
                                   result.scenes,
                                   result.identical,
                                   result.firstDifference));
    nano::check(result.scenes > 0, "the set has scenes the compute canvas draws");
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
    Console::print(Strings::format("[exact] {} on {}: {} scenes, {} identical {}",
                                   test,
                                   backendName(backend),
                                   result.scenes,
                                   result.identical,
                                   result.firstDifference));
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
} // namespace CanvasComputeTests
