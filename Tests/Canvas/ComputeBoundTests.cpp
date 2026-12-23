#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/CanvasGPU/CoverageKernels.h>
#include <eacp/Core/Utils/Random.h>

using namespace CanvasTesting;

namespace CanvasComputeBoundTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeCanvas;
using CanvasGPU::CoverageLimits;
using CanvasGPU::CoverageStatistics;

std::string number(double v)
{
    return Strings::format("{}", v);
}

// `count` slivers whose steep left edges, a few 1/4096 pixel apart, all cross
// one another inside pixel row 1, each closed near the right side: the row
// holds about count(count-1)/2 crossings and runs across the whole width.
Scene crossingRow(int width, int count, bool evenOdd, unsigned seed)
{
    auto random = Random {seed};
    auto scene = Scene {};
    scene.name =
        Strings::format("adversarial/{}/{}/{}", width, count, evenOdd ? "eo" : "nz");
    scene.width = width;
    scene.height = 3;
    scene.format = "alpha";

    auto cluster = random.get(1.0, 40.0);

    for (auto i = 0; i < count; ++i)
    {
        auto top = cluster + (i + random.get(0.0, 0.9)) / 4096.0;
        auto bottom =
            cluster + (1.3 * (count - 1 - i) + random.get(0.0, 0.9)) / 4096.0;
        auto slope = bottom - top;
        auto right = width - random.get(0.0, 30.0);

        scene.commands.add({"m", number(top - slope), "0"});
        scene.commands.add({"l", number(bottom + slope), "3"});
        scene.commands.add({"l", number(right), "3"});
        scene.commands.add({"l", number(right - random.get(0.0, 2.0)), "0"});
        scene.commands.add({"z"});
    }

    scene.commands.add({evenOdd ? "eofill" : "fill"});
    return scene;
}

// Edges and curves on canvases wider than 2046 and than 4096 pixels, with
// vertices on, near and across the multiples of 2046, 2048 and 4096.
Vector<Scene> wideScenes(int count, unsigned seed)
{
    auto random = Random {seed};
    auto scenes = Vector<Scene> {};

    for (auto index = 0; index < count; ++index)
    {
        auto& scene = scenes.create();
        scene.name = Strings::format("wide/{}", index);
        scene.width = random.get(2047, 6200);
        scene.height = random.get(2, 24);
        scene.format = "alpha";

        auto across = [&]
        {
            auto seams = Vector<double> {2046.0, 2048.0, 4092.0, 4096.0, 6138.0};
            auto seam = seams[random.get(0, (int) seams.size() - 1)];

            switch (random.get(0, 3))
            {
                case 0:
                    return seam + random.get(-4, 4) / 4096.0;
                case 1:
                    return seam + random.get(-30.0, 30.0);
                case 2:
                    return random.get(-20.0, scene.width + 20.0);
                default:
                    return std::round(seam) + random.get(-1, 1) / 8192.0;
            }
        };
        auto down = [&]
        { return random.get(-0.3 * scene.height, 1.3 * scene.height); };

        for (auto fill = random.get(1, 3); fill > 0; --fill)
        {
            scene.commands.add({"m", number(across()), number(down())});

            for (auto vertex = random.get(2, 12); vertex > 0; --vertex)
            {
                auto kind = random.get(0, 5);

                if (kind == 0)
                    scene.commands.add({"q",
                                        number(across()),
                                        number(down()),
                                        number(across()),
                                        number(down())});
                else if (kind == 1)
                    scene.commands.add({"c",
                                        number(across()),
                                        number(down()),
                                        number(across()),
                                        number(down()),
                                        number(across()),
                                        number(down())});
                else
                    scene.commands.add({"l", number(across()), number(down())});
            }

            scene.commands.add({"z"});
            auto ops = Vector<std::string> {"fill", "eofill", "fill", "clip"};
            scene.commands.add({ops[random.get(0, 3)]});
        }
    }

    return scenes;
}

struct Outcome
{
    int scenes = 0;
    int identical = 0;
    std::string firstDifference;
    CoverageStatistics worst;
};

Outcome drawAll(const Vector<Scene>& scenes, Backend backend, CoverageLimits limits)
{
    auto outcome = Outcome {};

    for (const auto& scene: scenes)
    {
        auto expected = replay(scene);

        if (!expected)
            continue;

        auto canvas = ComputeCanvas {scene.width, scene.height, backend, limits};
        replayOn(canvas, scene, {});
        auto mask = canvas.getMask();
        const auto& stats = canvas.statistics();
        auto& worst = outcome.worst;
        ++outcome.scenes;
        worst.submissions += stats.submissions;
        worst.largestGrant = std::max(worst.largestGrant, stats.largestGrant);
        worst.largestThreadUsed =
            std::max(worst.largestThreadUsed, stats.largestThreadUsed);
        worst.largestSubmissionBound =
            std::max(worst.largestSubmissionBound, stats.largestSubmissionBound);
        worst.largestSubmissionUsed =
            std::max(worst.largestSubmissionUsed, stats.largestSubmissionUsed);

        if (mask.pixels == expected->pixels)
            ++outcome.identical;
        else if (outcome.firstDifference.empty())
            outcome.firstDifference = scene.name;
    }

    return outcome;
}

Vector<Scene> adversarialScenes(int count)
{
    auto scenes = Vector<Scene> {};
    auto seed = 20261223u;

    for (auto width: {300, 3000, 6200})
        for (auto evenOdd: {false, true})
            scenes.add(crossingRow(width, count, evenOdd, seed++));

    return scenes;
}

void checkBound(const std::string& test,
                const Vector<Scene>& scenes,
                Backend backend,
                CoverageLimits limits)
{
    if (backend == Backend::device && !ComputeCanvas::hasDevice())
    {
        reportSkipped(test, "no GPU adapter");
        return;
    }

    if (backend == Backend::device)
        CanvasComputeCommon::requireAdapter();

    auto outcome = drawAll(scenes, backend, limits);
    const auto& worst = outcome.worst;
    Console::print(Strings::format(
        "[exact] {}: {} scenes, {} identical {}; {} submissions, a thread spent at "
        "most {} of {}, a submission at most {} of a bound {} under {}",
        test,
        outcome.scenes,
        outcome.identical,
        outcome.firstDifference,
        worst.submissions,
        worst.largestThreadUsed,
        limits.threadFuel,
        worst.largestSubmissionUsed,
        worst.largestSubmissionBound,
        limits.submissionFuel));

    nano::check(outcome.scenes == scenes.size(), "every scene is drawn");
    nano::check(outcome.identical == outcome.scenes, "every scene is identical");
    nano::check(worst.largestGrant <= limits.threadFuel, "grants within threadFuel");
    nano::check(worst.largestThreadUsed
                    < limits.threadFuel + CanvasGPU::CoverageCost::maxStep,
                "a thread stops within one step of its grant");
    nano::check(worst.largestSubmissionBound <= limits.submissionFuel,
                "a submission's bound within submissionFuel");
    nano::check(worst.largestSubmissionUsed <= worst.largestSubmissionBound,
                "a submission spends within its bound");
}

// Small limits, so that rows stop and resume many times.
constexpr auto smallLimits =
    CoverageLimits {.threadFuel = 3000, .submissionFuel = 40000};

auto tExecutorAdversarial =
    nano::test("Canvas/Compute/executorBoundedAdversarial") = []
{
    auto scenes = adversarialScenes(48);
    checkBound("Canvas/Compute/executorBoundedAdversarial",
               scenes,
               Backend::executor,
               smallLimits);
    checkBound("Canvas/Compute/executorBoundedAdversarial default limits",
               scenes,
               Backend::executor,
               {});
};

auto tDeviceAdversarial = nano::test("Canvas/Compute/deviceBoundedAdversarial") = []
{
    auto scenes = adversarialScenes(120);
    checkBound("Canvas/Compute/deviceBoundedAdversarial",
               scenes,
               Backend::device,
               smallLimits);
    checkBound("Canvas/Compute/deviceBoundedAdversarial default limits",
               scenes,
               Backend::device,
               {});
};

auto tExecutorWide = nano::test("Canvas/Compute/executorWideShapes") = []
{
    checkBound("Canvas/Compute/executorWideShapes",
               wideScenes(24, 20261223u),
               Backend::executor,
               smallLimits);
};

auto tDeviceWide = nano::test("Canvas/Compute/deviceWideShapes") = []
{
    checkBound("Canvas/Compute/deviceWideShapes",
               wideScenes(80, 20261224u),
               Backend::device,
               {});
};

// The quick set: fewer and smaller scenes of the cases above, for every run.
auto tQuickExecutorAdversarial =
    nano::test("Canvas/Compute/quick/executorBoundedAdversarial") = []
{
    auto scenes = adversarialScenes(16);
    checkBound("Canvas/Compute/quick/executorBoundedAdversarial",
               scenes,
               Backend::executor,
               smallLimits);
    checkBound("Canvas/Compute/quick/executorBoundedAdversarial default limits",
               scenes,
               Backend::executor,
               {});
};

auto tQuickDeviceAdversarial =
    nano::test("Canvas/Compute/quick/deviceBoundedAdversarial") = []
{
    auto scenes = adversarialScenes(40);
    checkBound("Canvas/Compute/quick/deviceBoundedAdversarial",
               scenes,
               Backend::device,
               smallLimits);
    checkBound("Canvas/Compute/quick/deviceBoundedAdversarial default limits",
               scenes,
               Backend::device,
               {});
};

auto tQuickExecutorWide = nano::test("Canvas/Compute/quick/executorWideShapes") = []
{
    checkBound("Canvas/Compute/quick/executorWideShapes",
               wideScenes(1, 20261223u),
               Backend::executor,
               smallLimits);
};

auto tQuickDeviceWide = nano::test("Canvas/Compute/quick/deviceWideShapes") = []
{
    checkBound("Canvas/Compute/quick/deviceWideShapes",
               wideScenes(6, 20261224u),
               Backend::device,
               {});
};
} // namespace CanvasComputeBoundTests
