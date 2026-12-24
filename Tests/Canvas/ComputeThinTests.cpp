#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/CanvasGPU/CoverageKernels.h>
#include <eacp/Core/Utils/Random.h>

#include <cmath>

using namespace CanvasTesting;

namespace CanvasComputeThinTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeCanvas;
using CanvasGPU::ComputeColorCanvas;
using CanvasGPU::CoverageLimits;
using CanvasGPU::CoverageStatistics;

constexpr int thinWidth = 64;
constexpr int thinHeight = 48;

std::string thinNumber(double v)
{
    return Strings::format("{}", v);
}

// Lines at most a pixel wide, and a few wider: polylines open and closed,
// tangles of short segments, curves, ellipses, rounded rects, rects and single
// horizontal or vertical segments, dashed or not, with every cap and join,
// under rotations and scales, clips and saves, crossing the edges, in colour
// or alpha.
Vector<Scene> randomThinScenes(int count, unsigned seed, bool color)
{
    auto random = Random {seed};
    auto scenes = Vector<Scene> {};

    for (auto index = 0; index < count; ++index)
    {
        auto& scene = scenes.create();
        scene.name = Strings::format("thin/{}", index);
        scene.width = thinWidth;
        scene.height = thinHeight;
        scene.format = color ? "rgba" : "alpha";

        auto x = [&] { return random.get(-0.2, 1.2) * thinWidth; };
        auto y = [&] { return random.get(-0.2, 1.2) * thinHeight; };
        auto add = [&](Vector<std::string> words) { scene.commands.add(words); };
        auto point = [&](const std::string& verb, double px, double py)
        { add({verb, thinNumber(px), thinNumber(py)}); };
        auto box = [&](const std::string& verb)
        {
            add({verb,
                 thinNumber(x()),
                 thinNumber(y()),
                 thinNumber(random.get(0.05, 0.8) * thinWidth),
                 thinNumber(random.get(0.05, 0.8) * thinHeight)});
        };

        auto addPath = [&](int kind)
        {
            switch (kind)
            {
                case 0:
                    point("m", x(), y());

                    for (auto i = random.get(1, 12); i > 0; --i)
                        point("l", x(), y());

                    if (random.get(0, 2) == 0)
                        add({"z"});

                    break;
                case 1:
                {
                    auto cx = random.get(8.0, thinWidth - 8.0);
                    auto cy = random.get(8.0, thinHeight - 8.0);
                    point("m", cx, cy);

                    for (auto i = random.get(40, 200); i > 0; --i)
                        point("l",
                              cx + random.get(-6.0, 6.0),
                              cy + random.get(-6.0, 6.0));

                    break;
                }
                case 2:
                    point("m", x(), y());
                    add({"q",
                         thinNumber(x()),
                         thinNumber(y()),
                         thinNumber(x()),
                         thinNumber(y())});
                    break;
                case 3:
                    point("m", x(), y());
                    add({"c",
                         thinNumber(x()),
                         thinNumber(y()),
                         thinNumber(x()),
                         thinNumber(y()),
                         thinNumber(x()),
                         thinNumber(y())});
                    break;
                case 4:
                    box("ellipse");
                    break;
                case 5:
                    add({"rrect",
                         thinNumber(x()),
                         thinNumber(y()),
                         thinNumber(random.get(4.0, 40.0)),
                         thinNumber(random.get(4.0, 30.0)),
                         thinNumber(random.get(0.5, 6.0)),
                         thinNumber(random.get(0.5, 6.0))});
                    break;
                case 6:
                    box("rect");
                    break;
                default:
                {
                    auto snap = [&](double v)
                    {
                        auto kind = random.get(0, 2);
                        return kind == 0   ? std::round(v)
                               : kind == 1 ? std::round(v) + 0.5
                                           : v;
                    };
                    auto from = Point {snap(x()), snap(y())};
                    auto length = random.get(-1.2, 1.2) * thinWidth;
                    point("m", from.x, from.y);

                    if (random.get(0, 1) == 0)
                        point("l", snap(from.x + length), from.y);
                    else
                        point("l", from.x, snap(from.y + length));

                    break;
                }
            }
        };

        auto scale = 1.0;
        auto scales = Vector<double> {};

        for (auto step = random.get(6, 24); step > 0; --step)
        {
            switch (random.get(0, 11))
            {
                case 0:
                    if (scales.size() < 6)
                    {
                        add({"save"});
                        scales.add(scale);

                        if (random.get(0, 1) == 0)
                        {
                            auto angle = random.get(0.0, 6.2832);
                            auto s = random.get(0.5, 2.0);
                            add({"ctm",
                                 thinNumber(s * std::cos(angle)),
                                 thinNumber(s * std::sin(angle)),
                                 thinNumber(-s * std::sin(angle)),
                                 thinNumber(s * std::cos(angle)),
                                 thinNumber(random.get(-10.0, 10.0)),
                                 thinNumber(random.get(-10.0, 10.0))});
                            scale *= s;
                        }
                    }

                    break;
                case 1:
                    if (!scales.empty())
                    {
                        add({"restore"});
                        scale = scales.back();
                        scales.erase(scales.end() - 1, scales.end());
                    }

                    break;
                case 2:
                    box(random.get(0, 1) == 0 ? "rect" : "ellipse");
                    add({"clip"});
                    break;
                case 3:
                    if (color)
                        add({"strokecolor",
                             thinNumber(random.get(0.0, 1.0)),
                             thinNumber(random.get(0.0, 1.0)),
                             thinNumber(random.get(0.0, 1.0)),
                             thinNumber(random.get(0.2, 1.0))});

                    break;
                case 4:
                {
                    auto dashes = random.get(0, 4);
                    auto words =
                        Vector<std::string> {"dash",
                                             thinNumber(random.get(0.0, 4.0)),
                                             std::to_string(dashes)};
                    auto tiny = random.get(0, 3) == 0;

                    for (auto i = 0; i < dashes; ++i)
                        words.add(thinNumber(tiny ? random.get(0.02, 0.3)
                                                  : random.get(0.05, 6.0)));

                    add(words);
                    break;
                }
                case 5:
                    add({"cap", std::to_string(random.get(0, 2))});
                    break;
                case 6:
                    add({"join", std::to_string(random.get(0, 2))});
                    break;
                case 7:
                    if (color)
                        add({"fillcolor",
                             thinNumber(random.get(0.0, 1.0)),
                             thinNumber(random.get(0.0, 1.0)),
                             thinNumber(random.get(0.0, 1.0)),
                             thinNumber(random.get(0.2, 1.0))});

                    box("rect");
                    add({"fill"});
                    break;
                default:
                {
                    // A tangle stays thin: as an outline its rows cross
                    // themselves many times over.
                    auto kind = random.get(0, 8);
                    auto widths = Vector<double> {
                        random.get(0.02, 1.0), 1.0, 0.5, random.get(1.0, 2.5)};
                    auto width = widths[random.get(0, kind == 1 ? 2 : 3)] / scale;
                    add({"width", thinNumber(width)});
                    addPath(kind);
                    add({"stroke"});
                    break;
                }
            }
        }
    }

    return scenes;
}

// A tangle of 20,000 segments and one segment drawn 5,000 times over; about
// 200,000 dashes along one long line; long lines, a single horizontal and a
// single vertical segment, a 45-degree line and curves that leave the canvas,
// across a wide canvas `tall` rows high.
Vector<Scene> adversarialThinScenes(int tall, bool color)
{
    auto random = Random {20261226u};
    auto scenes = Vector<Scene> {};
    auto format = std::string {color ? "rgba" : "alpha"};
    auto strokeColor = Vector<std::string> {
        "strokecolor", "0.8", "0.3", "0.1", color ? "0.7" : "1"};

    {
        auto& scene = scenes.create();
        scene.name = "thin/tangle";
        scene.width = 64;
        scene.height = 64;
        scene.format = format;
        scene.commands.add(strokeColor);
        scene.commands.add({"width", "0.9"});
        scene.commands.add({"m", "32", "32"});

        for (auto i = 0; i < 20000; ++i)
            scene.commands.add({"l",
                                thinNumber(random.get(8.0, 56.0)),
                                thinNumber(random.get(8.0, 56.0))});

        scene.commands.add({"stroke"});
        scene.commands.add({"width", "0.6"});

        for (auto i = 0; i < 5000; ++i)
        {
            scene.commands.add({"m", "3.3", "60.1"});
            scene.commands.add({"l", "61.2", "4.7"});
        }

        scene.commands.add({"stroke"});
    }

    {
        auto& scene = scenes.create();
        scene.name = "thin/dashes";
        scene.width = 2000;
        scene.height = 40;
        scene.format = format;
        scene.commands.add(strokeColor);
        scene.commands.add({"width", "1"});
        scene.commands.add({"dash", "0", "2", "0.004", "0.006"});
        scene.commands.add({"m", "1", "20.25"});
        scene.commands.add({"l", "1999", "21.75"});
        scene.commands.add({"stroke"});
    }

    {
        auto& scene = scenes.create();
        scene.name = Strings::format("thin/long{}", tall);
        scene.width = 2040;
        scene.height = tall;
        scene.format = format;
        auto h = (double) tall;
        auto line =
            [&](const std::string& width, double x0, double y0, double x1, double y1)
        {
            scene.commands.add({"width", width});
            scene.commands.add({"m", thinNumber(x0), thinNumber(y0)});
            scene.commands.add({"l", thinNumber(x1), thinNumber(y1)});
            scene.commands.add({"stroke"});
        };

        scene.commands.add(strokeColor);
        line("1", 0.3, 0.7, 2039.6, h - 0.8);
        line("0.7", 10.0, 5.0, 10.0 + h - 15.0, h - 10.0);
        scene.commands.add({"cap", "2"});
        line("1", 3.0, std::floor(h / 2) + 0.5, 2030.0, std::floor(h / 2) + 0.5);
        line("0.5", 1000.25, 2.0, 1000.25, h - 2.0);
        scene.commands.add({"cap", "0"});
        scene.commands.add({"width", "0.8"});
        scene.commands.add(
            {"ellipse", "-100", thinNumber(-h / 20), "2240", thinNumber(h * 1.1)});
        scene.commands.add({"stroke"});
        scene.commands.add({"width", "1"});
        scene.commands.add({"m", "5", thinNumber(h - 3)});
        scene.commands.add(
            {"c", "700", thinNumber(-h), "1300", thinNumber(2 * h), "2035", "3"});
        scene.commands.add({"stroke"});
    }

    return scenes;
}

struct ThinOutcome
{
    int scenes = 0;
    int drawn = 0;
    int identical = 0;
    std::string firstDifference;
    CoverageStatistics worst;
};

void addStatistics(CoverageStatistics& worst, const CoverageStatistics& stats)
{
    worst.submissions += stats.submissions;
    worst.largestSubmissionBound =
        std::max(worst.largestSubmissionBound, stats.largestSubmissionBound);
    worst.largestSubmissionUsed =
        std::max(worst.largestSubmissionUsed, stats.largestSubmissionUsed);
    worst.longestSubmission =
        std::max(worst.longestSubmission, stats.longestSubmission);
}

// Each scene on the compute canvas and on eacp-canvas, alpha or colour as the
// scene's format says: the bytes must be the same.
ThinOutcome drawThinScenes(const Vector<Scene>& scenes,
                           Backend backend,
                           CoverageLimits limits)
{
    auto outcome = ThinOutcome {};

    for (const auto& scene: scenes)
    {
        ++outcome.scenes;
        auto same = false;

        if (isColorFormat(scene.format))
        {
            auto expected = replayColor(scene, {});

            if (!expected)
                continue;

            auto canvas =
                ComputeColorCanvas {scene.width, scene.height, backend, limits};

            if (!replayOn(canvas, scene, {}))
                continue;

            same = bytesOf(canvas.getBitmap()) == bytesOf(*expected);
            addStatistics(outcome.worst, canvas.statistics());
        }
        else
        {
            auto expected = replay(scene, {});

            if (!expected)
                continue;

            auto canvas = ComputeCanvas {scene.width, scene.height, backend, limits};

            if (!replayOn(canvas, scene, {}))
                continue;

            same = canvas.getMask().pixels == expected->pixels;
            addStatistics(outcome.worst, canvas.statistics());
        }

        ++outcome.drawn;

        if (same)
            ++outcome.identical;
        else if (outcome.firstDifference.empty())
            outcome.firstDifference = scene.name;
    }

    return outcome;
}

void checkThin(const std::string& test,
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

    auto outcome = drawThinScenes(scenes, backend, limits);
    const auto& worst = outcome.worst;
    Console::print(Strings::format(
        "[exact] {}: {} scenes, {} drawn, {} identical {}; {} submissions, a "
        "submission at most {} of a bound {} under {}, the longest {:.1f} ms",
        test,
        outcome.scenes,
        outcome.drawn,
        outcome.identical,
        outcome.firstDifference,
        worst.submissions,
        worst.largestSubmissionUsed,
        worst.largestSubmissionBound,
        limits.submissionFuel,
        1000 * worst.longestSubmission));

    nano::check(outcome.drawn == outcome.scenes, "every scene is drawn");
    nano::check(outcome.identical == outcome.drawn, "every scene is identical");
    nano::check(worst.largestSubmissionBound <= limits.submissionFuel,
                "a submission's bound within submissionFuel");
}

// Small limits: items and resolves split over many submissions, and windows
// drawn in bands of `bandRows` rows.
CoverageLimits smallThinLimits(int width, int bandRows)
{
    return {.threadFuel = 3000,
            .submissionFuel = 40000,
            .hairlineWords =
                (std::int64_t) CanvasGPU::hairlineSumWords * width * bandRows};
}

// `count` random scenes, the first `smallCount` of them again under small
// limits, which take some thousand submissions a scene.
void checkRandomThin(
    const std::string& test, Backend backend, int count, int smallCount, bool color)
{
    auto scenes = randomThinScenes(count, color ? 20261227u : 20261228u, color);
    checkThin(test, scenes, backend, {});
    scenes.resize(smallCount);
    checkThin(
        test + " small limits", scenes, backend, smallThinLimits(thinWidth, 5));
}

void checkAdversarialThin(const std::string& test, Backend backend, int tall)
{
    for (auto color: {false, true})
    {
        auto scenes = adversarialThinScenes(tall, color);
        auto name = test + (color ? " colour" : " alpha");
        checkThin(name, scenes, backend, {});
        checkThin(
            name + " small limits", scenes, backend, smallThinLimits(2040, 24));
    }
}

auto tExecutorThinStrokes = nano::test("Canvas/Compute/executorThinStrokes") = []
{
    checkRandomThin(
        "Canvas/Compute/executorThinStrokes", Backend::executor, 40, 6, false);
    checkRandomThin(
        "Canvas/Compute/executorThinStrokes", Backend::executor, 40, 6, true);
};

auto tDeviceThinStrokes = nano::test("Canvas/Compute/deviceThinStrokes") = []
{
    checkRandomThin(
        "Canvas/Compute/deviceThinStrokes", Backend::device, 200, 20, false);
    checkRandomThin(
        "Canvas/Compute/deviceThinStrokes", Backend::device, 200, 20, true);
};

auto tExecutorThinAdversarial =
    nano::test("Canvas/Compute/executorThinAdversarial") = []
{
    checkAdversarialThin(
        "Canvas/Compute/executorThinAdversarial", Backend::executor, 300);
};

auto tDeviceThinAdversarial = nano::test("Canvas/Compute/deviceThinAdversarial") = []
{
    checkAdversarialThin(
        "Canvas/Compute/deviceThinAdversarial", Backend::device, 1000);
};

auto tQuickExecutorThinStrokes =
    nano::test("Canvas/Compute/quick/executorThinStrokes") = []
{
    checkRandomThin(
        "Canvas/Compute/quick/executorThinStrokes", Backend::executor, 6, 2, true);
};

auto tQuickDeviceThinStrokes =
    nano::test("Canvas/Compute/quick/deviceThinStrokes") = []
{
    checkRandomThin(
        "Canvas/Compute/quick/deviceThinStrokes", Backend::device, 40, 4, true);
};

auto tQuickDeviceThinAdversarial =
    nano::test("Canvas/Compute/quick/deviceThinAdversarial") = []
{
    checkAdversarialThin(
        "Canvas/Compute/quick/deviceThinAdversarial", Backend::device, 120);
};
} // namespace CanvasComputeThinTests
