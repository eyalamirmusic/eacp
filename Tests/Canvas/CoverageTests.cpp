#include "Common.h"
#include "ReferenceCoverage.h"

#include <eacp/Canvas/Flatten.h>
#include <eacp/Canvas/Stroke.h>
#include <eacp/Core/Utils/Random.h>

#include <functional>

using namespace CanvasTesting;
using nano::check;

namespace CanvasCoverageTests
{
using MakePieces = std::function<EdgePieces(Random&)>;

struct SeedRange
{
    int first = 0;
    int count = 0;
};

// "first count", for a longer run split over processes.
SeedRange seedRange(int quickCount)
{
    auto range = SeedRange {1, quickCount};

    auto wanted = getEnvValue("EACP_CANVAS_COVERAGE_SEEDS");

    if (!wanted.empty())
    {
        auto words = wordsOf(wanted);
        check(words.size() == 2);

        if (words.size() == 2)
            range = {std::atoi(words[0].c_str()), std::atoi(words[1].c_str())};
    }

    return range;
}

void checkAgainstReference(const std::string& name,
                           int quickCount,
                           const MakePieces& makePieces)
{
    auto seeds = seedRange(quickCount);
    auto counts = ReferenceCoverage::RowCounts {};
    auto masks = 0;
    auto differing = 0;

    for (auto seed = seeds.first; seed < seeds.first + seeds.count; ++seed)
    {
        auto random = Random {(unsigned) seed};
        auto pieces = makePieces(random);

        for (auto rule: {FillRule::nonZero, FillRule::evenOdd})
        {
            auto expected =
                ReferenceCoverage::accumulateCoverage(pieces, rule, counts);
            auto actual = accumulateCoverage(pieces, rule);
            ++masks;

            if (actual.pixels == expected.pixels)
                continue;

            if (++differing <= 5)
                Console::print(Strings::format(
                    "{}: seed {}, {} differs",
                    name,
                    seed,
                    rule == FillRule::nonZero ? "non-zero" : "even-odd"));
        }
    }

    Console::print(Strings::format("{}: {} masks, {} rows, {} with crossings, "
                                   "{} with ties, {} masks differ",
                                   name,
                                   masks,
                                   counts.rows,
                                   counts.crossed,
                                   counts.tied,
                                   differing));
    check(masks == 2 * seeds.count);
    check(differing == 0);
}

Point randomPoint(Random& random, double left, double right, double height)
{
    auto x = random.get(left, right);
    return {x, random.get(0.0, height)};
}

EdgePieces piecesOf(const Path& path, int width, int height)
{
    return buildEdgePieces(flatten(path), width, height);
}

EdgePieces polygons(Random& random)
{
    auto width = random.get(1, 48);
    auto height = random.get(1, 48);
    auto margin = random.get(0, 1) * 0.5;
    auto path = Path {};

    for (auto contour = random.get(1, 4); contour > 0; --contour)
    {
        for (auto i = random.get(3, 24); i > 0; --i)
        {
            auto p = Point {random.get(-margin, 1.0 + margin) * width,
                            random.get(-margin, 1.0 + margin) * height};
            path.lineTo(p);
        }

        path.close();
    }

    return piecesOf(path, width, height);
}

EdgePieces curves(Random& random)
{
    auto width = random.get(2, 48);
    auto height = random.get(2, 48);
    auto path = Path {};
    auto next = [&]
    { return randomPoint(random, -0.3 * width, 1.3 * width, 1.2 * height); };

    for (auto contour = random.get(1, 3); contour > 0; --contour)
    {
        path.moveTo(next());

        for (auto i = random.get(1, 6); i > 0; --i)
        {
            auto control = next();
            auto control2 = next();

            if (random.get(0, 1) == 0)
                path.quadTo(control, control2);
            else
                path.cubicTo(control, control2, next());
        }

        path.close();
    }

    path.addEllipse({random.get(-4.0, 20.0),
                     random.get(-4.0, 20.0),
                     random.get(0.1, 40.0),
                     random.get(0.1, 40.0)});
    return piecesOf(path, width, height);
}

// Vertices on a coarse grid, so edges coincide, touch and share vertices.
EdgePieces gridShapes(Random& random)
{
    auto size = random.get(2, 10);
    auto cells = 1 << random.get(0, 3);
    auto path = Path {};
    auto next = [&]
    {
        auto x = (double) random.get(-1, size * cells + 1) / cells;
        return Point {x, (double) random.get(-1, size * cells + 1) / cells};
    };

    for (auto contour = random.get(1, 6); contour > 0; --contour)
    {
        auto points = Vector<Point> {};

        for (auto i = random.get(3, 8); i > 0; --i)
            points.add(next());

        for (auto copy = random.get(1, 2); copy > 0; --copy)
        {
            for (const auto& p: points)
                path.lineTo(p);

            path.close();

            if (random.get(0, 1) == 0)
                std::reverse(points.begin(), points.end());
        }
    }

    return piecesOf(path, size, size);
}

EdgePieces fans(Random& random)
{
    auto size = random.get(1, 24);
    auto centre = randomPoint(random, 0.0, size, size);
    auto path = Path {};

    for (auto i = random.get(2, 40); i > 0; --i)
    {
        path.moveTo(centre);
        path.lineTo(randomPoint(random, -2.0, size + 2.0, size));
        path.lineTo(randomPoint(random, -2.0, size + 2.0, size));
        path.close();
    }

    return piecesOf(path, size, size);
}

// Triangles a few 1/4096 pixel wide, or many copies as far apart.
EdgePieces slivers(Random& random)
{
    constexpr auto unit = 1.0 / subpixelScale;
    auto size = random.get(1, 8);
    auto path = Path {};
    auto from = randomPoint(random, 0.0, size, size);
    auto to = randomPoint(random, 0.0, size, size);
    auto reach = random.get(1, 6) * unit;
    auto near = [&](Point p)
    {
        auto x = p.x + random.get(-reach, reach);
        return Point {x, p.y + random.get(-reach, reach)};
    };

    for (auto i = random.get(1, 16); i > 0; --i)
    {
        path.moveTo(near(from));
        path.lineTo(near(to));

        if (random.get(0, 1) == 0)
            path.lineTo(near({(from.x + to.x) / 2, (from.y + to.y) / 2}));
        else
            path.lineTo(near(from));

        path.close();
    }

    return piecesOf(path, size, size);
}

EdgePieces cutBySides(Random& random)
{
    auto wide = random.get(0, 1) == 0;
    auto width = wide ? random.get(200, 1500) : random.get(1, 6);
    auto height = wide ? random.get(1, 6) : random.get(100, 400);
    auto path = Path {};

    for (auto i = random.get(3, 20); i > 0; --i)
        path.lineTo({random.get(-1.0, 2.0) * width, random.get(-1.0, 2.0) * height});

    path.close();
    path.addRect({random.get(-1.0, 1.0) * width,
                  random.get(-1.0, 1.0) * height,
                  random.get(0.0, 2.0) * width,
                  random.get(0.0, 2.0) * height});
    return piecesOf(path, width, height);
}

EdgePieces waveforms(Random& random)
{
    auto step = random.get(0.3, 4.0);
    auto columns = random.get(20, 120);
    auto height = random.get(8, 60);
    auto levels = Vector<double> {};

    for (auto i = 0; i < columns; ++i)
        levels.add(random.get(0.0, 0.55) * height);

    auto path = Path {};

    for (auto i = 0; i < columns; ++i)
        path.lineTo({i * step, height / 2.0 + levels[i]});

    for (auto i = columns - 1; i >= 0; --i)
        path.lineTo({i * step, height / 2.0 - levels[i]});

    path.close();
    return piecesOf(path, (int) (columns * step), height);
}

EdgePieces strokes(Random& random)
{
    auto size = random.get(8, 40);
    auto style = StrokeStyle {};
    style.width = random.get(0.2, 8.0);
    style.cap = (LineCap) random.get(0, 2);
    style.join = (LineJoin) random.get(0, 2);
    auto path = Path {};
    auto points = random.get(2, 14);
    auto smooth = random.get(0, 1) == 0;

    for (auto i = 0; i < points; ++i)
    {
        auto p = randomPoint(random, -2.0, size + 2.0, size);

        if (smooth)
            p = {(double) i * size / points, size * (0.5 + 0.4 * std::sin(i * p.x))};

        path.lineTo(p);
    }

    if (random.get(0, 1) == 0)
        path.close();

    return piecesOf(strokeOutline(path, style), size, size);
}

// Pieces no contour would make: open windings, every kind of tie and near miss.
EdgePieces loosePieces(Random& random)
{
    auto pieces = EdgePieces {};
    pieces.width = random.get(1, 4);
    pieces.height = 8;
    pieces.rowStarts.add(0);

    for (auto row = 0; row < pieces.height; ++row)
    {
        auto coarse = (std::int64_t) 1 << random.get(0, 12);
        auto right = pieces.width * subpixelScale;
        auto spread = std::min(right, (std::int64_t) 1 << random.get(1, 14));
        auto left = random.get(std::int64_t {0}, right - spread);
        auto base = row * subpixelScale;

        auto along = [&](std::int64_t start, std::int64_t length)
        {
            auto offset = random.get(std::int64_t {0}, length);
            return start + (spread < coarse ? offset : offset / coarse * coarse);
        };
        auto height = [&]
        {
            return base
                   + random.get(std::int64_t {0}, subpixelScale / coarse) * coarse;
        };

        for (auto i = random.get(1, 24); i > 0; --i)
        {
            auto whole = random.get(0, 2) == 0;
            auto y0 = whole ? base : height();
            auto y1 = whole ? base + subpixelScale : height();

            if (random.get(0, 1) == 0)
                std::swap(y0, y1);

            if (y0 != y1)
                pieces.pieces.add(
                    {along(left, spread), y0, along(left, spread), y1});
        }

        pieces.rowStarts.add(pieces.pieces.size());
    }

    return pieces;
}

auto tPolygons = nano::test("Canvas/Coverage/polygonsMatchReference") = []
{ checkAgainstReference("polygons", 300, polygons); };

auto tCurves = nano::test("Canvas/Coverage/curvesMatchReference") = []
{ checkAgainstReference("curves", 200, curves); };

auto tGridShapes = nano::test("Canvas/Coverage/coincidentEdgesMatchReference") = []
{ checkAgainstReference("coincident", 600, gridShapes); };

auto tFans = nano::test("Canvas/Coverage/sharedVertexMatchesReference") = []
{ checkAgainstReference("fans", 150, fans); };

auto tSlivers = nano::test("Canvas/Coverage/sliversMatchReference") = []
{ checkAgainstReference("slivers", 600, slivers); };

auto tCutBySides = nano::test("Canvas/Coverage/clippedShapesMatchReference") = []
{ checkAgainstReference("clipped", 150, cutBySides); };

auto tWaveforms = nano::test("Canvas/Coverage/waveformsMatchReference") = []
{ checkAgainstReference("waveforms", 60, waveforms); };

auto tStrokes = nano::test("Canvas/Coverage/strokesMatchReference") = []
{ checkAgainstReference("strokes", 200, strokes); };

auto tLoosePieces = nano::test("Canvas/Coverage/loosePiecesMatchReference") = []
{ checkAgainstReference("loose", 600, loosePieces); };
} // namespace CanvasCoverageTests
