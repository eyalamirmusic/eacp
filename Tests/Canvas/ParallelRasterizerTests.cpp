#include "Common.h"

#include <eacp/Canvas/ParallelRasterizer.h>
#include <eacp/Core/Utils/Random.h>

using namespace CanvasTesting;
using nano::check;

namespace ParallelRasterizerTests
{
struct Drawing
{
    Mask serial() const
    {
        if (rule == FillRule::evenOdd)
            return rasterize(shape.outline, rule, width, height);

        return strokeCoverage(shape, width, height);
    }

    DeviceStroke shape;
    FillRule rule = FillRule::nonZero;
    int width = 0;
    int height = 0;
};

Path randomPath(Random& random, int width, int height, int points)
{
    auto path = Path {};
    auto next = [&]
    {
        auto x = random.get(-0.2, 1.2) * width;
        return Point {x, random.get(-0.2, 1.2) * height};
    };

    for (auto i = 0; i < points; ++i)
    {
        if (random.get(0, 3) != 0)
            path.lineTo(next());
        else
        {
            auto control = next();
            path.quadTo(control, next());
        }
    }

    path.close();
    return path;
}

Path waveform(Random& random, int width, int height)
{
    auto path = Path {};

    for (auto x = 0; x < width; ++x)
        path.lineTo({(double) x, height * random.get(0.5, 1.0)});

    for (auto x = width - 1; x >= 0; --x)
        path.lineTo({(double) x, height * random.get(0.0, 0.5)});

    path.close();
    return path;
}

Drawing fill(const Path& path, FillRule rule, int width, int height)
{
    auto drawing = Drawing {.rule = rule, .width = width, .height = height};
    drawing.shape.outline = path;
    return drawing;
}

Drawing stroke(const Path& path, double strokeWidth, int width, int height)
{
    auto style = StrokeStyle {.width = strokeWidth, .join = LineJoin::round};
    return {
        .shape = *deviceStroke(path, style, {}), .width = width, .height = height};
}

Drawing randomDrawing(Random& random, int largest)
{
    auto width = random.get(1, largest);
    auto height = random.get(1, largest);
    auto path = randomPath(random, width, height, random.get(2, 12));

    switch (random.get(0, 4))
    {
        case 0:
            return stroke(path, 1.0, width, height);
        case 1:
            return stroke(path, random.get(1.5, 6.0), width, height);
        case 2:
            path.clear();
            path.addRect({0.3, 0.4, width * 0.7, height * 0.6});
            return fill(path, FillRule::nonZero, width, height);
        case 3:
            return fill(path, FillRule::evenOdd, width, height);
        default:
            return fill(path, FillRule::nonZero, width, height);
    }
}

Vector<MaskRequest> requestsFor(const Vector<Drawing>& drawings)
{
    auto requests = Vector<MaskRequest> {};

    for (const auto& drawing: drawings)
        requests.add({drawing.shape, drawing.rule, drawing.width, drawing.height});

    return requests;
}

struct Rasterizers
{
    Rasterizers()
    {
        for (auto participants: {1, 2, 3, 8, 64})
            for (auto nanoseconds: {0.0, 1000.0, 25'000.0})
                all.createNew(ParallelRasterizerOptions {participants, nanoseconds});
    }

    void checkAgainstSerial(const Vector<Drawing>& drawings)
    {
        auto expected = Vector<Mask> {};

        for (const auto& drawing: drawings)
            expected.add(drawing.serial());

        auto requests = requestsFor(drawings);

        for (auto& rasterizer: all)
        {
            auto actual = rasterizer->rasterize(requests);
            auto differing = std::abs(actual.size() - expected.size());

            for (auto i = 0; i < std::min(actual.size(), expected.size()); ++i)
                if (actual[i].width != expected[i].width
                    || actual[i].height != expected[i].height
                    || actual[i].pixels != expected[i].pixels)
                    ++differing;

            check(differing == 0);
        }
    }

    OwnedVector<ParallelRasterizer> all;
};

bool hasCoverage(const Drawing& drawing)
{
    auto mask = drawing.serial();
    auto isCovered = [](std::uint8_t value) { return value != 0; };
    return std::any_of(mask.pixels.begin(), mask.pixels.end(), isCovered);
}

auto tRandomShapes = nano::test("Canvas/Parallel/randomShapesMatchSerial") = []
{
    auto rasterizers = Rasterizers {};

    for (auto seed = 1; seed <= 40; ++seed)
    {
        auto random = Random {(unsigned) seed};
        auto drawings = Vector<Drawing> {};

        for (auto i = random.get(1, 6); i > 0; --i)
            drawings.add(randomDrawing(random, 160));

        rasterizers.checkAgainstSerial(drawings);
    }
};

auto tManySmall = nano::test("Canvas/Parallel/manySmallMasksMatchSerial") = []
{
    auto random = Random {7};
    auto drawings = Vector<Drawing> {};

    for (auto i = 0; i < 600; ++i)
        drawings.add(randomDrawing(random, 24));

    check(std::any_of(drawings.begin(), drawings.end(), hasCoverage));
    Rasterizers {}.checkAgainstSerial(drawings);
};

auto tOneLarge = nano::test("Canvas/Parallel/oneLargeMaskMatchesSerial") = []
{
    auto random = Random {11};
    auto path = waveform(random, 1200, 500);
    auto rasterizers = Rasterizers {};

    for (const auto& drawing: {fill(path, FillRule::nonZero, 1200, 500),
                               fill(path, FillRule::evenOdd, 1200, 500),
                               stroke(path, 4.0, 1200, 500)})
    {
        check(hasCoverage(drawing));
        rasterizers.checkAgainstSerial({drawing});
    }
};

auto tMixedSizes = nano::test("Canvas/Parallel/largeAmongSmallMatchesSerial") = []
{
    auto random = Random {13};
    auto drawings = Vector<Drawing> {};

    for (auto i = 0; i < 40; ++i)
        drawings.add(randomDrawing(random, 30));

    auto path = waveform(random, 900, 300);
    drawings.add(fill(path, FillRule::nonZero, 900, 300));
    drawings.add(randomDrawing(random, 30));

    Rasterizers {}.checkAgainstSerial(drawings);
};

auto tEmptyAndOneRow = nano::test("Canvas/Parallel/emptyAndOneRowMatchSerial") = []
{
    auto random = Random {17};
    auto rasterizers = Rasterizers {};
    rasterizers.checkAgainstSerial({});

    auto outside = Path {};
    outside.moveTo({-50.0, -50.0});
    outside.lineTo({-40.0, -10.0});
    outside.lineTo({-90.0, -30.0});
    outside.close();

    auto drawings = Vector<Drawing> {};
    drawings.add(fill({}, FillRule::nonZero, 0, 0));
    drawings.add(fill({}, FillRule::nonZero, 20, 20));
    drawings.add(fill(outside, FillRule::evenOdd, 20, 20));

    for (const auto& drawing: drawings)
        rasterizers.checkAgainstSerial({drawing});

    for (auto width: {1, 31, 32, 33, 700})
    {
        auto path = randomPath(random, width, 1, 60);
        drawings.add(fill(path, FillRule::nonZero, width, 1));
        drawings.add(fill(path, FillRule::evenOdd, 1, width));
        rasterizers.checkAgainstSerial({drawings.back()});
    }

    rasterizers.checkAgainstSerial(drawings);
};

struct Contours
{
    Vector<Polygon> polygons;
    int width = 0;
    int height = 0;
};

Contours contoursOf(const Path& path, int width, int height)
{
    return {flatten(path), width, height};
}

bool samePiece(const EdgePiece& a, const EdgePiece& b)
{
    return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1;
}

bool samePieces(const EdgePieces& a, const EdgePieces& b)
{
    return a.width == b.width && a.height == b.height && a.rowStarts == b.rowStarts
           && std::equal(a.pieces.begin(),
                         a.pieces.end(),
                         b.pieces.begin(),
                         b.pieces.end(),
                         samePiece);
}

// The results are reused from one call to the next.
struct EdgeBuilders
{
    void checkAgainstSerial(const Vector<Contours>& shapes)
    {
        auto expected = Vector<EdgePieces> {};

        for (const auto& shape: shapes)
        {
            expected.add(buildEdgePieces(shape.polygons, shape.width, shape.height));
            pieceCount += expected.back().pieces.size();
        }

        results.resize(shapes.size());
        auto requests = Vector<EdgeRequest> {};

        for (auto i = 0; i < shapes.size(); ++i)
            requests.add(
                {shapes[i].polygons, shapes[i].width, shapes[i].height, results[i]});

        for (auto& rasterizer: rasterizers.all)
        {
            rasterizer->buildEdges(requests);
            auto differing = 0;

            for (auto i = 0; i < shapes.size(); ++i)
                if (!samePieces(results[i], expected[i]))
                    ++differing;

            check(differing == 0);
        }
    }

    Rasterizers rasterizers;
    Vector<EdgePieces> results;
    int pieceCount = 0;
};

auto tEdgesRandom = nano::test("Canvas/Parallel/randomEdgesMatchSerial") = []
{
    auto builders = EdgeBuilders {};

    for (auto seed = 1; seed <= 40; ++seed)
    {
        auto random = Random {(unsigned) seed};
        auto shapes = Vector<Contours> {};

        for (auto i = random.get(1, 5); i > 0; --i)
        {
            auto width = random.get(1, 300);
            auto height = random.get(1, 300);
            auto path = randomPath(random, width, height, random.get(2, 40));
            path.addRect({0.3, 0.4, width * 0.7, height * 0.6});
            shapes.add(contoursOf(path, width, height));
        }

        builders.checkAgainstSerial(shapes);
    }

    check(builders.pieceCount > 0);
};

auto tEdgesHuge = nano::test("Canvas/Parallel/hugeEdgesMatchSerial") = []
{
    auto triangle = Path {};
    triangle.moveTo({-3.0, 0.25});
    triangle.lineTo({1999.5, 1490.75});
    triangle.lineTo({2.0, 3.0});
    triangle.close();

    auto clipped = Path {};
    clipped.moveTo({-1.0e6, -2.0e6});
    clipped.lineTo({3.0e6, 5.0e6});
    clipped.lineTo({900.0, -1.0e9});
    clipped.lineTo({-1.0e9, 700.0});
    clipped.close();

    auto builders = EdgeBuilders {};
    builders.checkAgainstSerial({contoursOf(triangle, 2000, 1500)});
    check(builders.pieceCount > 0);
    builders.checkAgainstSerial({contoursOf(clipped, 1000, 800)});
    builders.checkAgainstSerial(
        {contoursOf(triangle, 2000, 1500), contoursOf(clipped, 1000, 800)});
};

auto tEdgesTiny = nano::test("Canvas/Parallel/manyTinyEdgesMatchSerial") = []
{
    auto random = Random {19};
    auto path = Path {};
    auto next = Point {300.0, 200.0};

    for (auto i = 0; i < 30'000; ++i)
    {
        next.x += random.get(-0.9, 0.9);
        next.y += random.get(-0.9, 0.9);
        path.lineTo(next);

        if (random.get(0, 99) == 0)
            path.close();
    }

    path.close();

    auto builders = EdgeBuilders {};
    builders.checkAgainstSerial({contoursOf(path, 600, 400)});
    check(builders.pieceCount > 0);
    builders.checkAgainstSerial({contoursOf(waveform(random, 1500, 300), 1500, 300),
                                 contoursOf(path, 310, 205)});
};

auto tEdgesTied = nano::test("Canvas/Parallel/repeatedEdgesKeepTheirOrder") = []
{
    auto path = Path {};

    for (auto i = 0; i < 200; ++i)
    {
        path.moveTo({10.0, 10.0});
        path.lineTo({10.0, 90.0 - i % 3});
        path.lineTo({80.0 + i % 5, 50.0});
        path.close();
    }

    auto builders = EdgeBuilders {};
    builders.checkAgainstSerial({contoursOf(path, 100, 100)});
    check(builders.pieceCount > 0);
};

auto tEdgesDegenerate =
    nano::test("Canvas/Parallel/emptyAndOneRowEdgesMatchSerial") = []
{
    auto random = Random {23};
    auto builders = EdgeBuilders {};
    builders.checkAgainstSerial({});

    auto shapes = Vector<Contours> {};
    shapes.add({});
    shapes.add({.width = 20, .height = 20});
    shapes.add({{Polygon {}, Polygon {{3.0, 4.0}}}, 20, 20});
    shapes.add(contoursOf(randomPath(random, 50, 50, 20), 0, 0));

    for (auto width: {1, 33, 900})
    {
        shapes.add(contoursOf(randomPath(random, width, 1, 60), width, 1));
        shapes.add(contoursOf(randomPath(random, 1, width, 60), 1, width));
    }

    for (const auto& shape: shapes)
        builders.checkAgainstSerial({shape});

    check(builders.pieceCount > 0);
    builders.checkAgainstSerial(shapes);
};
} // namespace ParallelRasterizerTests
