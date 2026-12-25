#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>

using namespace CanvasTesting;

namespace CanvasComputeCrossingTests
{
using CanvasGPU::Backend;
using CanvasGPU::ComputeColorCanvas;
using CanvasGPU::CoverageLimits;

constexpr int width = 96;
constexpr int height = 6;
constexpr int sliverCount = 14;

struct CrossingScene
{
    std::string name;
    Path path;
};

void addPolygon(Path& path, const Vector<Point>& points)
{
    path.moveTo(points[0]);

    for (auto i = 1; i < points.size(); ++i)
        path.lineTo(points[i]);

    path.close();
}

void addReversed(Path& path, Vector<Point> points)
{
    std::reverse(points.begin(), points.end());
    addPolygon(path, points);
}

// The edges (left, low)-(right, high) and (right, low)-(left, high), which
// cross halfway, joined by vertical sides.
Vector<Point> bowtie(double left, double right, double low, double high)
{
    return {{left, low}, {right, high}, {right, low}, {left, high}};
}

Path nearlyFlat()
{
    auto path = Path {};
    addPolygon(path, bowtie(0.3, 95.6, 0.5, 1.5));
    addReversed(path, bowtie(2.0, 94.0, 2.1, 2.9));
    addPolygon(path, {{0.0, 3.2}, {96.0, 3.25}, {96.0, 3.9}, {0.0, 3.2002}});
    addReversed(path, {{0.0, 3.9}, {96.0, 3.1}, {96.0, 4.7}});
    return path;
}

// Slivers whose steep left edges all cross one another in row 2 of column 7.
Path crowdedColumn()
{
    auto path = Path {};

    for (auto i = 0; i < sliverCount; ++i)
    {
        auto top = 7.2 + i * 3.1 / 4096.0;
        auto bottom = 7.2 + (sliverCount - i) * 4.3 / 4096.0;
        auto right = 60.0 + i * 1.7;
        addPolygon(path, {{top, 2.0}, {bottom, 3.0}, {right, 3.0}, {right, 2.0}});
    }

    return path;
}

// Edges crossing at x = 16 and 32 exactly, some with a vertical edge there, and
// edges that only meet there.
Path onColumnBoundary()
{
    auto path = Path {};
    addPolygon(path, bowtie(10.0, 22.0, 2.1, 2.9));
    addReversed(path, bowtie(15.5, 16.5, 1.0, 4.0));
    addPolygon(path, {{16.0, 0.5}, {16.0, 5.5}, {20.0, 5.5}, {20.0, 0.5}});
    addPolygon(path, bowtie(31.75, 32.25, 1.25, 1.75));
    addPolygon(path, {{32.0, 2.0}, {40.0, 2.3}, {32.0, 2.7}, {24.0, 2.4}});
    addPolygon(path, {{48.0, 2.5}, {52.0, 1.5}, {52.0, 3.5}});
    addPolygon(path, {{48.0, 2.5}, {44.0, 3.5}, {44.0, 1.5}});
    addPolygon(path, bowtie(88.0, 104.0, 2.0, 3.0));
    return path;
}

// Edges lying on one another, whole or in part, in either direction.
Path coincident()
{
    auto path = Path {};
    auto sloped = Vector<Point> {{4.5, 0.5}, {80.5, 4.5}, {60.0, 5.5}};
    addPolygon(path, sloped);
    addPolygon(path, sloped);
    addReversed(path, sloped);
    addPolygon(path, {{23.5, 1.5}, {42.5, 2.5}, {30.0, 5.0}});
    addReversed(path, bowtie(8.0, 72.0, 2.0, 3.0));
    addPolygon(path, bowtie(8.0, 72.0, 2.0, 3.0));
    return path;
}

// A flat shape whose vertices lie on whole columns, so that in every row each
// column holds other pieces, most starting at the y where others end.
Path shortLived(double span)
{
    auto points = Vector<Point> {};
    auto sagAt = [&](int x) { return x * (span - x) / (span * span); };

    for (auto x = 0; x <= (int) span; ++x)
        points.add({(double) x, 1.5 + std::round(256 * sagAt(x)) / 64});

    for (auto x = (int) span; x > 0; --x)
        points.add({(double) x, 1.25 - std::round(64 * sagAt(x)) / 64});

    auto path = Path {};
    addPolygon(path, points);
    addPolygon(path, {{0.0, 1.0}, {span, 1.375}, {span, 2.0}, {0.0, 1.75}});
    addPolygon(path, bowtie(0.5, span - 0.5, 1.25, 1.875));
    return path;
}

Vector<CrossingScene> crossingScenes()
{
    return {{"nearly flat edges", nearlyFlat()},
            {"crossings within a column", crowdedColumn()},
            {"crossings on a column boundary", onColumnBoundary()},
            {"coincident edges", coincident()},
            {"short-lived pieces", shortLived(width)}};
}

template <typename CanvasType>
Vector<std::uint8_t> drawn(CanvasType& canvas, const Path& path, FillRule rule)
{
    canvas.setFillColor(0.2, 0.4, 0.8, 0.9);
    canvas.fill(path, rule);
    return bytesOf(canvas.getBitmap());
}

bool canDraw(const std::string& test, Backend backend)
{
    if (backend == Backend::executor)
        return true;

    if (!CanvasGPU::ComputeCanvas::hasDevice())
    {
        reportSkipped(test, "no GPU adapter");
        return false;
    }

    CanvasComputeCommon::requireAdapter();
    return true;
}

// Testing the crowded column's crossings alone takes several grants.
void checkCrossings(const std::string& test, Backend backend)
{
    if (!canDraw(test, backend))
        return;

    constexpr auto pausing =
        CoverageLimits {.threadFuel = 3000, .submissionFuel = 40000};

    for (const auto& scene: crossingScenes())
        for (auto rule: {FillRule::nonZero, FillRule::evenOdd})
        {
            auto reference = ColorCanvas {width, height};
            auto expected = drawn(reference, scene.path, rule);

            auto canvas = ComputeColorCanvas {width, height, backend, pausing};
            nano::check(drawn(canvas, scene.path, rule) == expected, scene.name);
        }
}

auto tExecutorCrossings =
    nano::test("Canvas/Compute/quick/executorEdgeCrossings") = []
{ checkCrossings("Canvas/Compute/quick/executorEdgeCrossings", Backend::executor); };

auto tDeviceCrossings = nano::test("Canvas/Compute/quick/deviceEdgeCrossings") = []
{ checkCrossings("Canvas/Compute/quick/deviceEdgeCrossings", Backend::device); };

// A grant of one unit stops every row after every iteration of its loop.
void checkPauseAfterEveryStep(const std::string& test, Backend backend)
{
    if (!canDraw(test, backend))
        return;

    constexpr auto side = 7;
    constexpr auto everyStep = CoverageLimits {.threadFuel = 1};
    auto path = shortLived(side);

    auto reference = ColorCanvas {side, 3};
    auto expected = drawn(reference, path, FillRule::nonZero);

    auto canvas = ComputeColorCanvas {side, 3, backend, everyStep};
    nano::check(drawn(canvas, path, FillRule::nonZero) == expected,
                "identical when stopped after every step");
    nano::check(canvas.statistics().largestGrant == 1, "a unit per submission");
}

auto tExecutorEveryStep =
    nano::test("Canvas/Compute/quick/executorPauseEveryStep") = []
{
    checkPauseAfterEveryStep("Canvas/Compute/quick/executorPauseEveryStep",
                             Backend::executor);
};

auto tDeviceEveryStep = nano::test("Canvas/Compute/quick/devicePauseEveryStep") = []
{
    checkPauseAfterEveryStep("Canvas/Compute/quick/devicePauseEveryStep",
                             Backend::device);
};

// With one row and no limit in its way, the grant is the row's whole bound.
auto tWorkBound = nano::test("Canvas/Compute/quick/rowWorkBound") = []
{
    constexpr auto unlimited =
        CoverageLimits {.threadFuel = std::int64_t {1} << 28,
                        .submissionFuel = std::int64_t {1} << 30};

    for (const auto& scene: crossingScenes())
        for (auto row = 0; row < height; ++row)
        {
            auto shifted = Canvas::transformed(scene.path, {.ty = (double) -row});

            auto canvas =
                ComputeColorCanvas {width, 1, Backend::executor, unlimited};
            canvas.setFillColor(0.2, 0.4, 0.8, 0.9);
            canvas.fill(shifted, FillRule::nonZero);

            const auto& stats = canvas.statistics();
            nano::check(stats.submissions <= 1, scene.name);
            nano::check(stats.largestThreadUsed <= stats.largestGrant, scene.name);
        }
};

auto tDiscSubmissions = nano::test("Canvas/Compute/quick/discInOneSubmission") = []
{
    constexpr auto side = 256;
    auto disc = Path {};
    disc.addEllipse({16, 16, 224, 224});

    auto canvas = ComputeColorCanvas {side, side, Backend::executor};
    canvas.setFillColor(0.2, 0.4, 0.8);
    canvas.fill(disc);
    nano::check(canvas.statistics().submissions == 1);
};
} // namespace CanvasComputeCrossingTests
