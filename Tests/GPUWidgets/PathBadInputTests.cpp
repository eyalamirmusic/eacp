#include <eacp/GPUWidgets/GPUWidgets.h>

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Time.h>

#include <NanoTest/NanoTest.h>

#include <atomic>
#include <cmath>
#include <limits>
#include <memory>

using namespace nano;
using namespace eacp;
using namespace eacp::GPUWidgets;

namespace PathBadInputTests
{
namespace
{
using Graphics::Point;
using Graphics::Rect;

constexpr auto infinity = std::numeric_limits<float>::infinity();
constexpr auto notANumber = std::numeric_limits<float>::quiet_NaN();
constexpr auto largestFloat = std::numeric_limits<float>::max();
const auto dial = Rect {0.f, 0.f, 100.f, 100.f};

Path triangleTo(const Point& far)
{
    auto path = Path {};
    path.moveTo({2.f, 2.f});
    path.lineTo(far);
    path.lineTo({2.f, 30.f});
    path.close();

    return path;
}

Path barOf(float width, float height)
{
    auto path = Path {};
    path.addRect({0.f, 0.f, width, height});

    return path;
}

Path arcOver(float fromRadians, float toRadians)
{
    auto path = Path {};
    path.addArc(dial, fromRadians, toRadians, true);

    return path;
}

int pointsOf(const Path& path)
{
    auto count = 0;

    for (const auto& sub: path.getSubPaths())
        count += sub.points.size();

    return count;
}

bool holdsNothing(const PathRasterizer& rasterizer)
{
    auto bounds = rasterizer.getCoveredBounds();

    return rasterizer.isEmpty() && rasterizer.getCoverageWidth() == 0
           && rasterizer.getCoverageHeight() == 0
           && rasterizer.getSegmentCount() == 0 && rasterizer.getTileCount() == 0
           && rasterizer.getCellCount() == 0 && rasterizer.getEntryBound() == 0
           && rasterizer.getEntryCount() == 0 && rasterizer.getSegmentTests() == 0
           && bounds.w == 0.f && bounds.h == 0.f;
}

Path lineBetween(const Point& from, const Point& to)
{
    auto path = Path {};
    path.moveTo(from);
    path.lineTo(to);

    return path;
}

bool samePoints(const Path& a, const Path& b)
{
    const auto& first = a.getSubPaths();
    const auto& second = b.getSubPaths();

    if (first.size() != second.size())
        return false;

    for (auto i = 0; i < first.size(); ++i)
    {
        const auto& p = first[i].points;
        const auto& q = second[i].points;

        if (first[i].closed != second[i].closed || p.size() != q.size())
            return false;

        for (auto j = 0; j < p.size(); ++j)
            if (p[j].x != q[j].x || p[j].y != q[j].y)
                return false;
    }

    return true;
}

// Work that takes too long is left running, so it cannot hang the suite.
template <typename Work>
bool finishesAndPasses(const Work& work)
{
    if (!Platform::hasThreads())
        return work();

    struct Outcome
    {
        std::atomic<bool> done {false};
        std::atomic<bool> passed {false};
    };

    auto outcome = std::make_shared<Outcome>();

    auto run = [outcome, work]
    {
        outcome->passed = work();
        outcome->done = true;
    };

    Threads::launch(run, {.name = "PathBadInput deadline", .joinAtShutdown = false});

    auto isDone = [outcome] { return outcome->done.load(); };

    return Time::waitUntil(isDone, Time::MS {10'000}) && outcome->passed;
}

bool dashesTo(const Path& path, const DashPattern& dash, const Path& expected)
{
    auto matches = [=] { return samePoints(dashPath(path, dash), expected); };

    return finishesAndPasses(matches);
}

bool dashesToItself(const Path& path, const DashPattern& dash)
{
    return dashesTo(path, dash, path);
}

// Holds an ordinary path before it is given a bad one.
struct UsedRasterizer
{
    UsedRasterizer() { reuse(); }

    void reuse()
    {
        rasterizer.setScale(1.f);
        rasterizer.setPixelPhase({});
        rasterizer.setPath(ordinary);
        check(!rasterizer.isEmpty() && rasterizer.getTileCount() > 0);
    }

    bool isEmptiedBy(const Path& path)
    {
        rasterizer.setPath(path);
        auto emptied = holdsNothing(rasterizer);
        reuse();

        return emptied;
    }

    bool isEmptiedAt(float scale, const Point& phase)
    {
        rasterizer.setScale(scale);
        rasterizer.setPixelPhase(phase);

        return isEmptiedBy(ordinary);
    }

    Path ordinary = triangleTo({40.f, 10.f});
    PathRasterizer rasterizer;
};
} // namespace

auto tRasterizerNotFinite =
    test("PathBadInput/aRasterizerGivenAPathThatIsNotFiniteIsEmpty") = []
{
    auto used = UsedRasterizer {};

    for (auto bad: {notANumber, infinity, -infinity})
    {
        check(used.isEmptiedBy(triangleTo({bad, 10.f})));
        check(used.isEmptiedBy(triangleTo({10.f, bad})));
        check(used.isEmptiedBy(triangleTo({bad, bad})));
    }
};

auto tRasterizerPlacement =
    test("PathBadInput/aRasterizerWhoseScaleOrPhaseIsNotFiniteIsEmpty") = []
{
    auto used = UsedRasterizer {};

    for (auto bad: {notANumber, infinity, -infinity})
    {
        check(used.isEmptiedAt(bad, {}));
        check(used.isEmptiedAt(1.f, {bad, 0.f}));
        check(used.isEmptiedAt(1.f, {0.f, bad}));
    }

    check(used.isEmptiedAt(0.f, {}));
    check(used.isEmptiedAt(-1.f, {}));
};

auto tRasterizerHuge = test("PathBadInput/coverageTooLargeToCountIsEmpty") = []
{
    auto used = UsedRasterizer {};

    for (auto reach: {1e8f, 1e9f, -1e9f, 1e18f, largestFloat, -largestFloat})
    {
        check(used.isEmptiedBy(triangleTo({reach, 10.f})));
        check(used.isEmptiedBy(triangleTo({10.f, reach})));
        check(used.isEmptiedBy(triangleTo({reach, reach})));
    }

    check(used.isEmptiedBy(barOf(1e6f, 1e6f)), "too many cells between its sides");
    check(used.isEmptiedAt(largestFloat, {}));
};

auto tRasterizerEntries = test("PathBadInput/tooManyTileEntriesToCountIsEmpty") = []
{
    constexpr auto height = 16'000'000.f;

    auto zigzag = Path {};
    zigzag.moveTo({0.f, 0.f});

    for (auto i = 1; i <= 2200; ++i)
        zigzag.lineTo({(float) (i % 100), i % 2 == 0 ? 0.f : height});

    check(UsedRasterizer {}.isEmptiedBy(zigzag));
};

auto tRasterizerLarge = test("PathBadInput/coverageAboveATextureLimitIsHeld") = []
{
    auto rasterizer = PathRasterizer {};

    rasterizer.setPath(barOf(100'000.f, 4.f));
    check(!rasterizer.isEmpty() && rasterizer.getCoverageWidth() == 100'002);

    rasterizer.setPath(barOf(32'766.f, 32'766.f));
    check(rasterizer.getCoverageWidth() == 32'768);
    check(rasterizer.getCoverageHeight() == 32'768);
    check(rasterizer.getCellCount() == 2048 * 32'768);
};

auto tRasterizerFar = test("PathBadInput/aSmallPathFarAwayStaysInItsCoverage") = []
{
    auto rasterizer = PathRasterizer {};

    for (auto far: {1e7f, 1e9f, 1e20f, 1e30f, -1e30f})
    {
        auto path = Path {};
        path.addRect({far, far, 64.f, 128.f});
        rasterizer.setPath(path);

        for (auto coordinate: rasterizer.getSegments())
            check(std::abs(coordinate) <= 1024.f);
    }
};

auto tStrokeNotFinite =
    test("PathBadInput/aStrokeThatIsNotFiniteOrPositiveIsEmpty") = []
{
    for (auto cap: {LineCap::Butt, LineCap::Round, LineCap::Square})
    {
        for (auto width: {notANumber, infinity, -infinity, 0.f, -2.f})
            check(strokeToFill(triangleTo({40.f, 10.f}), {width, cap}).isEmpty());

        for (auto bad: {notANumber, infinity, -infinity})
        {
            auto broken = triangleTo({bad, 10.f});

            check(strokeToFill(broken, {2.f, cap}).isEmpty());
            check(dashPath(broken, {{4.f, 2.f}, 0.f}).isEmpty());
        }
    }
};

auto tDashHugePath = test("PathBadInput/aHugePathInOrdinaryDashesIsSolid") = []
{
    for (auto reach: {1e9f, -1e9f, 1e18f, 1e30f, largestFloat, -largestFloat})
    {
        check(dashesToItself(triangleTo({reach, 10.f}), {{4.f, 2.f}}));
        check(dashesToItself(triangleTo({reach, reach}), {{4.f, 2.f}, -3.f}));
    }
};

auto tDashHugeLengths = test("PathBadInput/aHugePathInHugeDashesIsDashed") = []
{
    auto dashesTwice = []
    {
        auto line = lineBetween({0.f, 0.f}, {3e38f, 0.f});
        auto dashes = dashPath(line, {{1e38f, 1e38f}});

        return dashes.isFinite() && dashes.getSubPaths().size() == 2;
    };

    check(finishesAndPasses(dashesTwice));

    auto corner = Point {largestFloat, largestFloat};
    auto opposite = Point {-largestFloat, -largestFloat};
    check(dashesToItself(lineBetween(opposite, corner), {{1e38f, 1e38f}}),
          "a length past the largest float is solid");
};

auto tDashTiny = test("PathBadInput/tinyDashesOnALongLineAreSolid") = []
{
    auto line = lineBetween({0.f, 0.f}, {1000.f, 0.f});

    for (auto length: {1e-3f, 1e-6f, 1e-30f, 1e-45f})
    {
        check(dashesToItself(line, {{length, length}}));
        check(dashesToItself(line, {{length}, 1e30f}));
    }
};

auto tDashLimit = test("PathBadInput/dashesAndGapsAreCountedAlongTheWholePath") = []
{
    auto dashCountOf = [](const Path& path)
    { return dashPath(path, {{0.5f, 0.5f}}).getSubPaths().size(); };

    auto atLimit = lineBetween({0.f, 0.f}, {32'768.f, 0.f});
    check(dashCountOf(atLimit) == 32'768);

    auto pastLimit = lineBetween({0.f, 0.f}, {32'768.5f, 0.f});
    check(dashCountOf(pastLimit) == 1);

    auto twoLines = lineBetween({0.f, 0.f}, {16'384.f, 0.f});
    twoLines.moveTo({0.f, 8.f});
    twoLines.lineTo({16'384.f, 8.f});
    check(dashCountOf(twoLines) == 32'768);

    twoLines.lineTo({16'384.f, 9.f});
    check(dashCountOf(twoLines) == 2);
};

auto tDashBelowStep = test("PathBadInput/dashesBelowTheFloatStepEnd") = []
{
    auto dashesAreBounded = []
    {
        auto line = lineBetween({0.f, 0.f}, {1e7f, 0.f});
        auto dashes = dashPath(line, {{1e-4f, 1000.f, 1e-4f, 1e-4f}});

        return dashes.isFinite() && dashes.getSubPaths().size() > 1
               && dashes.getSubPaths().size() <= 20'010;
    };

    check(finishesAndPasses(dashesAreBounded));
};

auto tDashBadPattern = test("PathBadInput/aBadDashLengthOrOffsetIsSolid") = []
{
    auto line = lineBetween({0.f, 0.f}, {16.f, 0.f});

    for (auto bad: {notANumber, -infinity, -1.f})
    {
        check(dashesToItself(line, {{bad}}));
        check(dashesToItself(line, {{4.f, bad}}));
        check(dashesToItself(line, {{bad, 4.f}}));
    }

    for (auto bad: {notANumber, infinity, -infinity})
        check(dashesToItself(line, {{4.f, 2.f}, bad}));
};

auto tDashEndless = test("PathBadInput/anInfiniteDashLengthReachesTheEnd") = []
{
    auto line = lineBetween({0.f, 0.f}, {16.f, 0.f});
    auto firstFour = lineBetween({0.f, 0.f}, {4.f, 0.f});

    check(dashesTo(line, {{infinity, 1.f}}, line));
    check(dashesTo(line, {{4.f, infinity}}, firstFour));
    check(dashesTo(line, {{4.f, infinity}, -5.f}, firstFour));
    check(dashesTo(line, {{4.f, infinity}, 5.f}, Path {}));
    check(dashesTo(line, {{largestFloat, largestFloat}, -5.f}, line));
};

auto tDashOrdinary = test("PathBadInput/ordinaryDashesKeepTheirExactPoints") = []
{
    auto expected = Path {};

    auto addDash = [&](std::initializer_list<Point> points)
    {
        auto started = false;

        for (const auto& point: points)
        {
            if (started)
                expected.lineTo(point);
            else
                expected.moveTo(point);

            started = true;
        }
    };

    addDash({{2.25f, 0.f}, {5.25f, 0.f}});
    addDash({{6.75f, 0.f}, {9.25f, 0.f}});
    addDash({{12.25f, 0.f}, {13.75f, 0.f}});
    addDash({{16.f, 0.25f}, {16.f, 3.25f}});
    addDash({{16.f, 4.75f}, {16.f, 7.25f}});
    addDash({{16.f, 10.25f}, {16.f, 11.75f}});
    addDash({{16.f, 14.25f}, {16.f, 16.f}, {14.75f, 16.f}});
    addDash({{13.25f, 16.f}, {10.75f, 16.f}});
    addDash({{7.75f, 16.f}, {6.25f, 16.f}});
    addDash({{3.75f, 16.f}, {0.75f, 16.f}});
    addDash({{0.f, 15.25f}, {0.f, 12.75f}});
    addDash({{0.f, 9.75f}, {0.f, 8.25f}});
    addDash({{0.f, 5.75f}, {0.f, 2.75f}});
    addDash({{0.f, 1.25f}, {0.f, 0.f}});

    auto dashes = dashPath(barOf(16.f, 16.f), {{3.f, 1.5f, 2.5f}, -2.25f});
    check(samePoints(dashes, expected));
};

auto tStrokeHuge = test("PathBadInput/aHugeRoundStrokeHasBoundedDiscs") = []
{
    auto dot = Path {};
    dot.moveTo({10.f, 10.f});

    for (auto width: {1e7f, 1e18f, 1e30f})
    {
        auto points = pointsOf(strokeToFill(dot, {width, LineCap::Round}));

        check(points <= 256);
    }

    check(pointsOf(strokeToFill(dot, {1e7f, LineCap::Round})) == 256);
};

auto tCurves = test("PathBadInput/curvesOfAnySizeHaveBoundedSegments") = []
{
    for (auto bad: {notANumber, infinity, -infinity, 1e18f, largestFloat})
    {
        auto path = Path {};
        path.moveTo({0.f, 0.f});
        path.quadTo(bad, 0.f, 10.f, 10.f);
        path.cubicTo(bad, 0.f, 0.f, bad, 10.f, 10.f);
        path.addEllipse({0.f, 0.f, bad, bad});
        path.addRoundedRect({0.f, 0.f, 20.f, 20.f}, bad);
        path.addRoundedRect({0.f, 0.f, bad, bad}, 5.f);

        check(pointsOf(path) <= 8 * 520);
        check(std::isfinite(bad) || !path.isFinite());
    }
};

auto tFlatness = test("PathBadInput/aFlatnessThatIsNotANumberIsTheFinest") = []
{
    auto path = Path {};
    path.setFlatness(notANumber);
    check(path.getFlatness() == epsilon);

    path.setFlatness(0.25f);
    check(path.getFlatness() == 0.25f);
};

auto tArcNotFinite = test("PathBadInput/anArcThatIsNotFiniteLeavesNoFinitePath") = []
{
    for (auto bad: {notANumber, infinity, -infinity})
    {
        check(!arcOver(bad, 1.f).isFinite());
        check(!arcOver(0.f, bad).isFinite());
        check(!arcOver(bad, bad).isFinite());
        check(pointsOf(arcOver(0.f, bad)) <= 2);

        auto pie = Path {};
        pie.addPieSegment(dial, 0.f, bad, 0.5f);
        check(!pie.isFinite());
    }
};

auto tArcHuge = test("PathBadInput/aHugeSweepIsBoundedAndEndsInPlace") = []
{
    const auto mostPoints = 256 * pointsOf(arcOver(0.f, 2.f * pi));

    for (auto sweep: {1700.f, -1700.f, 5000.f, 1e6f, -1e6f, 1e9f, largestFloat})
    {
        auto path = arcOver(0.f, sweep);
        auto bounds = path.getBounds();

        check(path.isFinite());
        check(pointsOf(path) <= mostPoints);
        check(Maths::nearlyEqual(bounds.w, 100.f, 0.1f));
        check(Maths::nearlyEqual(bounds.h, 100.f, 0.1f));
    }

    for (auto sweep: {1700.f, -1700.f, 5000.f, 1e6f, -1e6f})
    {
        const auto path = arcOver(0.f, sweep);
        const auto& end = path.getSubPaths()[0].points.back();

        check(Maths::nearlyEqual(end.x, 50.f + 50.f * std::sin(sweep), 0.05f));
        check(Maths::nearlyEqual(end.y, 50.f - 50.f * std::cos(sweep), 0.05f));
    }
};

auto tArcTurns = test("PathBadInput/anArcOfSeveralTurnsKeepsThemAll") = []
{
    const auto perTurn = pointsOf(arcOver(0.f, 2.f * pi)) - 1;

    for (auto turns: {2, 3, 10, 200})
    {
        auto points = pointsOf(arcOver(0.f, 2.f * pi * (float) turns)) - 1;

        check(points >= perTurn * turns && points <= perTurn * turns + 8);
    }
};
} // namespace PathBadInputTests
