#include "Common.h"

#include <eacp/Canvas/Rasterizer.h>
#include <eacp/Canvas/Stroke.h>
#include <eacp/TestSupport/Pixels.h>

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <cmath>

using namespace nano;
using namespace eacp;
using namespace eacp::UI;
using namespace eacp::Testing;

namespace PathRendererTests
{
namespace
{
struct AtlasHost final : ComponentHost
{
    using ComponentHost::deviceRestored;
    using ComponentHost::getAtlasTexture;
};

struct Drawn final : Component
{
    Drawn() { shape.setBacking(PathShape::Backing::Mask); }

    void paint(UI::Graphics& g) override
    {
        beforeFill();
        g.setColour(red);
        g.fillPath(shape);
    }

    Callback beforeFill = [] {};
    PathShape shape {*this};
};

struct Tree
{
    explicit Tree(float size = 200.f) { settle(host, root, size); }

    Drawn& add(const Rect& where)
    {
        auto& drawn = shapes.createNew();
        root.addAndMakeVisible(drawn);
        drawn.setBounds(where);

        return drawn;
    }

    eacp::Graphics::Image render(float scale = 1.f)
    {
        return host.renderToImage(scale);
    }

    Component root;
    OwnedVector<Drawn> shapes;
    AtlasHost host;
};

Vector<std::uint8_t> atlasMask(const Tree& tree, const Drawn& drawn)
{
    const auto& texture = *tree.host.getAtlasTexture();
    auto uv = drawn.shape.getMaskUV();
    auto size = (float) texture.width();
    auto region = Rect {uv.x * size, uv.y * size, uv.w * size, uv.h * size};
    auto texelBytes = GPU::bytesPerPixel(texture.format());
    auto texels = (int) std::lround(region.w) * (int) std::lround(region.h);

    auto bytes = Vector<std::uint8_t> {};
    bytes.resize(texels * texelBytes);
    texture.read(region, bytes.data());

    auto coverage = Vector<std::uint8_t> {};

    for (auto i = 0; i < texels; ++i)
        coverage.add(bytes[i * texelBytes]);

    return coverage;
}

// Where a shape's mask sits, in device pixels from its owner's corner.
struct Placement
{
    Placement(const Drawn& drawn, float scaleToUse)
        : scale(scaleToUse)
        , phase(PathShape::pixelPhaseOf({drawn.getBounds().x, drawn.getBounds().y},
                                        scaleToUse))
    {
        auto bounds = drawn.shape.getBounds();
        left = std::round(bounds.x * scale + phase.x);
        top = std::round(bounds.y * scale + phase.y);
        width = (int) std::lround(bounds.w * scale);
        height = (int) std::lround(bounds.h * scale);
    }

    Canvas::Transform toMask() const
    {
        return {.a = scale,
                .d = -scale,
                .tx = phase.x - left,
                .ty = height - (phase.y - top)};
    }

    double scale = 1.0;
    Point phase;
    double left = 0.0;
    double top = 0.0;
    int width = 0;
    int height = 0;
};

Vector<std::uint8_t> directFill(const Drawn& drawn,
                                const Canvas::Path& path,
                                Canvas::FillRule rule,
                                float scale)
{
    auto placement = Placement {drawn, scale};

    return Canvas::rasterize(Canvas::transformed(path, placement.toMask()),
                             rule,
                             placement.width,
                             placement.height)
        .pixels;
}

Vector<std::uint8_t> directStroke(const Drawn& drawn,
                                  const Canvas::Path& path,
                                  const Canvas::StrokeStyle& style,
                                  float scale)
{
    auto placement = Placement {drawn, scale};
    auto stroke = Canvas::deviceStroke(path, style, placement.toMask());

    return Canvas::strokeCoverage(*stroke, placement.width, placement.height).pixels;
}

// The stroke in a mask reaching `margin` pixels past the shape's on every side.
Canvas::Mask roomyStroke(const Drawn& drawn,
                         const Canvas::Path& path,
                         const Canvas::StrokeStyle& style,
                         float scale,
                         int margin)
{
    auto placement = Placement {drawn, scale};
    auto toMask = placement.toMask();
    toMask.tx += margin;
    toMask.ty += margin;

    return Canvas::strokeCoverage(*Canvas::deviceStroke(path, style, toMask),
                                  placement.width + 2 * margin,
                                  placement.height + 2 * margin);
}

struct Comparison
{
    bool sameInside = true;
    bool clearOutside = true;
    bool drawsSomething = false;
};

Comparison compareWithRoomy(const Vector<std::uint8_t>& mask,
                            const Canvas::Mask& roomy,
                            int margin)
{
    auto result = Comparison {};
    auto width = roomy.width - 2 * margin;
    auto height = roomy.height - 2 * margin;

    if (mask.size() != width * height)
        return {.sameInside = false};

    for (auto row = 0; row < roomy.height; ++row)
    {
        for (auto column = 0; column < roomy.width; ++column)
        {
            auto value = roomy.pixels[row * roomy.width + column];
            auto x = column - margin;
            auto y = row - margin;

            if (x < 0 || y < 0 || x >= width || y >= height)
                result.clearOutside &= value == 0;
            else
                result.sameInside &= value == mask[y * width + x];

            result.drawsSomething |= value != 0;
        }
    }

    return result;
}

template <typename PathType>
PathType linesThrough(const Vector<Point>& points, float scale)
{
    auto path = PathType {};
    path.moveTo({points[0].x / scale, points[0].y / scale});

    for (auto i = 1; i < points.size(); ++i)
        path.lineTo({points[i].x / scale, points[i].y / scale});

    return path;
}

Vector<Point> wave()
{
    auto points = Vector<Point> {};

    for (auto x = 0; x <= 30; ++x)
        points.add({5.f + (float) x, 20.f + 12.f * std::sin((float) x * 0.4f)});

    return points;
}

bool sameBytes(const Vector<std::uint8_t>& a, const Vector<std::uint8_t>& b)
{
    return !a.empty() && std::ranges::equal(a, b);
}

bool hasInk(const Vector<std::uint8_t>& mask)
{
    return std::ranges::any_of(mask, [](std::uint8_t value) { return value > 200; });
}

template <typename PathType>
PathType flag()
{
    auto path = PathType {};
    path.moveTo({3.25f, 2.5f});
    path.lineTo({30.5f, 9.75f});
    path.lineTo({8.f, 14.25f});
    path.lineTo({5.5f, 31.f});
    path.close();

    return path;
}

template <typename PathType>
PathType zigzag()
{
    auto path = PathType {};
    path.moveTo({6.25f, 8.5f});
    path.lineTo({30.5f, 12.75f});
    path.lineTo({10.f, 20.25f});
    path.lineTo({28.f, 33.5f});

    return path;
}

template <typename PathType>
PathType pentagram()
{
    auto path = PathType {};
    path.moveTo({20.f, 3.f});
    path.lineTo({30.f, 34.f});
    path.lineTo({4.f, 14.f});
    path.lineTo({36.f, 14.f});
    path.lineTo({10.f, 34.f});
    path.close();

    return path;
}

const auto uiFlag = [] { return flag<GPUWidgets::Path>(); };
const auto canvasFlag = [] { return flag<Canvas::Path>(); };

bool holdsFlag(const Tree& tree, const Drawn& drawn, float scale = 1.f)
{
    auto direct = directFill(drawn, canvasFlag(), Canvas::FillRule::nonZero, scale);

    return hasInk(direct) && sameBytes(atlasMask(tree, drawn), direct);
}
} // namespace

auto tDefaults = test("PathRenderer/theComputeRendererIsTheDefault") = []
{
    auto tree = Tree {};
    auto& drawn = tree.add({10.f, 10.f, 40.f, 40.f});

    check(tree.host.getPathRenderer() == PathRenderer::Compute);
    check(!drawn.shape.getRenderer().has_value());
};

auto tFillBytes = test("PathRenderer/aCanvasFillIsWhatCanvasRasterizes") = []
{
    if (!hasDevice())
        return;

    for (auto scale: {1.f, 2.f})
    {
        for (auto corner: {Point {10.f, 12.f}, Point {10.25f, 12.625f}})
        {
            auto tree = Tree {};
            tree.host.setPathRenderer(PathRenderer::Canvas);

            auto& filled = tree.add({corner.x, corner.y, 40.f, 40.f});
            filled.shape.setPath(uiFlag());

            auto& star = tree.add({corner.x + 60.f, corner.y, 40.f, 40.f});
            star.shape.setPath(pentagram<GPUWidgets::Path>(),
                               GPUWidgets::FillRule::EvenOdd);

            tree.render(scale);

            check(holdsFlag(tree, filled, scale));

            check(sameBytes(atlasMask(tree, star),
                            directFill(star,
                                       pentagram<Canvas::Path>(),
                                       Canvas::FillRule::evenOdd,
                                       scale)));
        }
    }
};

auto tManyMasks = test("PathRenderer/manyCanvasMasksInAFrameEachHoldTheirOwn") = []
{
    if (!hasDevice())
        return;

    auto star = []<typename PathType>(PathType path, float size)
    {
        for (auto i = 0; i < 101; ++i)
        {
            auto angle = (float) (i * 50) * 6.2831853f / 101.f;
            path.lineTo({size * (0.5f + 0.45f * std::cos(angle)),
                         size * (0.5f + 0.45f * std::sin(angle))});
        }

        path.close();
        return path;
    };

    auto tree = Tree {600.f};
    tree.host.setPathRenderer(PathRenderer::Canvas);

    for (auto i = 0; i < 48; ++i)
        tree.add({(float) (i % 8) * 50.f, (float) (i / 8) * 50.f, 48.f, 48.f});

    tree.add({200.f, 300.f, 300.f, 300.f});

    for (auto frame = 0; frame < 3; ++frame)
    {
        auto sizeOf = [&](int index)
        {
            return index == 48 ? 290.f + (float) frame : 20.f + index * 0.5f + frame;
        };

        for (auto i = 0; i < tree.shapes.size(); ++i)
            tree.shapes[i]->shape.setPath(star(GPUWidgets::Path {}, sizeOf(i)));

        tree.render();

        for (auto i = 0; i < tree.shapes.size(); ++i)
        {
            const auto& drawn = *tree.shapes[i];
            auto direct = directFill(drawn,
                                     star(Canvas::Path {}, sizeOf(i)),
                                     Canvas::FillRule::nonZero,
                                     1.f);

            check(hasInk(direct) && sameBytes(atlasMask(tree, drawn), direct));
        }
    }
};

auto tStrokeBytes = test("PathRenderer/aCanvasStrokeIsWhatCanvasStrokes") = []
{
    if (!hasDevice())
        return;

    struct Case
    {
        GPUWidgets::StrokeStyle style;
        Canvas::StrokeStyle expected;
    };

    const auto cases = {Case {{.width = 4.f}, {.width = 4.0, .miterLimit = 4.0}},
                        Case {{.width = 5.f,
                               .cap = GPUWidgets::LineCap::Round,
                               .join = GPUWidgets::LineJoin::Round},
                              {.width = 5.0,
                               .cap = Canvas::LineCap::round,
                               .join = Canvas::LineJoin::round,
                               .miterLimit = 4.0}},
                        Case {{.width = 3.f,
                               .cap = GPUWidgets::LineCap::Square,
                               .join = GPUWidgets::LineJoin::Bevel},
                              {.width = 3.0,
                               .cap = Canvas::LineCap::square,
                               .join = Canvas::LineJoin::bevel,
                               .miterLimit = 4.0}},
                        Case {{.width = 0.5f}, {.width = 0.5, .miterLimit = 4.0}}};

    for (auto scale: {1.f, 2.f})
    {
        for (const auto& [style, expected]: cases)
        {
            auto tree = Tree {};
            tree.host.setPathRenderer(PathRenderer::Canvas);

            auto& open = tree.add({10.25f, 12.f, 40.f, 40.f});
            open.shape.setStroke(zigzag<GPUWidgets::Path>(), style);

            auto& closed = tree.add({80.f, 12.5f, 40.f, 40.f});
            closed.shape.setStroke(uiFlag(), style);

            tree.render(scale);

            check(sameBytes(
                atlasMask(tree, open),
                directStroke(open, zigzag<Canvas::Path>(), expected, scale)));
            check(sameBytes(atlasMask(tree, closed),
                            directStroke(closed, canvasFlag(), expected, scale)));
        }
    }
};

auto tThinStrokes = test("PathRenderer/aThinCanvasStrokeFitsItsMask") = []
{
    if (!hasDevice())
        return;

    struct Line
    {
        const char* name;
        Vector<Point> pixels;
    };

    // The steep and diagonal ones end just inside a pixel column, where the
    // band reaches furthest past the end.
    const auto lines = {
        Line {"level", {{6.25f, 14.5f}, {30.75f, 14.5f}}},
        Line {"level on a pixel edge", {{6.f, 14.f}, {30.f, 14.f}}},
        Line {"level in two", {{6.25f, 14.f}, {18.f, 14.f}, {30.75f, 14.f}}},
        Line {"vertical", {{14.5f, 6.25f}, {14.5f, 30.75f}}},
        Line {"vertical in two", {{14.f, 6.f}, {14.f, 18.f}, {14.f, 30.5f}}},
        Line {"shallow", {{5.75f, 9.f}, {34.25f, 17.f}}},
        Line {"steep", {{9.f, 5.75f}, {17.f, 34.25f}}},
        Line {"diagonal down", {{8.75f, 8.f}, {20.75f, 20.f}}},
        Line {"diagonal to a pixel edge", {{8.25f, 8.f}, {20.25f, 20.f}}},
        Line {"diagonal up", {{8.f, 20.75f}, {20.f, 8.75f}}},
        Line {"diagonal up to a pixel edge", {{8.f, 20.25f}, {20.f, 8.25f}}},
        Line {"wave", wave()}};

    struct Cap
    {
        GPUWidgets::LineCap cap;
        Canvas::LineCap expected;
    };

    const auto caps = {Cap {GPUWidgets::LineCap::Butt, Canvas::LineCap::butt},
                       Cap {GPUWidgets::LineCap::Square, Canvas::LineCap::square}};

    constexpr auto margin = 16;

    for (auto scale: {1.f, 2.f})
    {
        for (auto corner: {Point {10.f, 12.f}, Point {10.25f, 12.625f}})
        {
            for (auto pixelWidth: {1.f, 0.5f})
            {
                for (const auto& [cap, expectedCap]: caps)
                {
                    for (const auto& [name, pixels]: lines)
                    {
                        auto tree = Tree {80.f};
                        tree.host.setPathRenderer(PathRenderer::Canvas);

                        auto width = pixelWidth / scale;
                        auto& drawn = tree.add({corner.x, corner.y, 40.f, 40.f});
                        drawn.shape.setStroke(
                            linesThrough<GPUWidgets::Path>(pixels, scale),
                            {.width = width, .cap = cap});
                        tree.render(scale);

                        auto roomy = roomyStroke(
                            drawn,
                            linesThrough<Canvas::Path>(pixels, scale),
                            {.width = width, .cap = expectedCap, .miterLimit = 4.0},
                            scale,
                            margin);
                        auto result =
                            compareWithRoomy(atlasMask(tree, drawn), roomy, margin);
                        auto label = Strings::format(
                            "{}, {} px, scale {}", name, pixelWidth, scale);

                        check(result.sameInside, label);
                        check(result.clearOutside, label + ", outside");
                        check(result.drawsSomething, label + ", drawn");
                    }
                }
            }
        }
    }
};

auto tSamePlace = test("PathRenderer/bothRenderersPutAShapeInTheSamePlace") = []
{
    if (!hasDevice())
        return;

    for (auto scale: {1.f, 2.f})
    {
        auto renderWith = [scale](PathRenderer renderer)
        {
            auto tree = Tree {80.f};
            tree.host.setPathRenderer(renderer);
            tree.add({10.f, 12.f, 40.f, 40.f}).shape.setPath(uiFlag());

            return tree.render(scale);
        };

        auto compute = renderWith(PathRenderer::Compute);
        auto canvas = renderWith(PathRenderer::Canvas);
        auto pixel = [scale](float position) { return (int) (position * scale); };

        check(isRed(canvas.at(pixel(17.f), pixel(18.f))), "inside, near the top");
        check(isRed(canvas.at(pixel(33.f), pixel(21.f))), "and to the right");
        check(!isRed(canvas.at(pixel(33.f), pixel(38.f))), "but not below that");
        check(largestDifference(compute, canvas) <= 4);
    }
};

auto tHostSwitch = test("PathRenderer/switchingTheHostMakesTheMasksAgain") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};
    auto& follows = tree.add({10.f, 10.f, 40.f, 40.f});
    auto& pinned = tree.add({60.f, 10.f, 40.f, 40.f});

    follows.shape.setStroke(zigzag<GPUWidgets::Path>(), {.width = 0.5f});
    pinned.shape.setStroke(zigzag<GPUWidgets::Path>(), {.width = 0.5f});
    pinned.shape.setRenderer(PathRenderer::Compute);

    tree.render();
    auto computed = atlasMask(tree, follows);

    tree.render();
    check(tree.host.getLastPaintedComponentCount() == 0, "settled");

    tree.host.setPathRenderer(PathRenderer::Canvas);
    tree.render();

    auto isCanvasStroke = [&]
    {
        return sameBytes(atlasMask(tree, follows),
                         directStroke(follows,
                                      zigzag<Canvas::Path>(),
                                      {.width = 0.5, .miterLimit = 4.0},
                                      1.f));
    };

    check(tree.host.getLastPaintedComponentCount() == 1, "the one that follows");
    check(isCanvasStroke());
    check(sameBytes(atlasMask(tree, pinned), computed));

    tree.render();
    check(tree.host.getLastPaintedComponentCount() == 0, "settled again");
    check(isCanvasStroke());

    tree.host.setPathRenderer(PathRenderer::Compute);
    tree.render();

    check(tree.host.getLastPaintedComponentCount() == 1);
    check(sameBytes(atlasMask(tree, follows), computed));
};

auto tShapeSwitch = test("PathRenderer/aShapeOverridesItsHost") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};
    auto& drawn = tree.add({10.f, 10.f, 40.f, 40.f});
    auto& other = tree.add({60.f, 10.f, 40.f, 40.f});
    drawn.shape.setPath(uiFlag());
    other.shape.setPath(uiFlag());

    tree.render();
    auto computed = atlasMask(tree, drawn);
    check(tree.host.getLastSharedMaskCount() == 1);

    drawn.shape.setRenderer(PathRenderer::Canvas);
    tree.render();

    check(tree.host.getLastPaintedComponentCount() == 1);
    check(tree.host.getLastSharedMaskCount() <= 1);
    check(holdsFlag(tree, drawn));
    check(sameBytes(atlasMask(tree, other), computed), "the other one is untouched");

    drawn.shape.setRenderer(PathRenderer::Canvas);
    tree.render();
    check(tree.host.getLastPaintedComponentCount() == 0, "the same choice again");

    drawn.shape.setRenderer({});
    tree.render();

    check(tree.host.getLastPaintedComponentCount() == 1);
    check(sameBytes(atlasMask(tree, drawn), computed));
};

auto tNeighbours = test("PathRenderer/anUploadLeavesTheOtherMasksAlone") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {400.f};

    for (auto i = 0; i < 12; ++i)
    {
        auto& drawn =
            tree.add({(float) (i % 4) * 50.f, (float) (i / 4) * 50.f, 40.f, 40.f});

        auto path = GPUWidgets::Path {};
        path.addEllipse({2.f, 2.f, 20.f + (float) i * 0.5f, 30.f});
        drawn.shape.setPath(path);

        if (i % 2 == 0)
            drawn.shape.setRenderer(PathRenderer::Canvas);
    }

    tree.render();

    auto before = Vector<Vector<std::uint8_t>> {};

    for (const auto& drawn: tree.shapes)
        before.add(atlasMask(tree, *drawn));

    auto changed = 6;
    auto smaller = GPUWidgets::Path {};
    smaller.addEllipse({2.f, 2.f, 15.f, 20.f});
    tree.shapes[changed]->shape.setPath(smaller);
    tree.render();

    for (auto i = 0; i < tree.shapes.size(); ++i)
        check(sameBytes(atlasMask(tree, *tree.shapes[i]), before[i])
                  == (i != changed),
              Strings::format("shape {}", i));
};

auto tAtlasMoves = test("PathRenderer/canvasMasksSurviveTheAtlasMoving") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {500.f};
    tree.host.setPathRenderer(PathRenderer::Canvas);

    auto& drawn = tree.add({10.f, 10.f, 40.f, 40.f});
    drawn.shape.setPath(uiFlag());
    tree.render();

    auto sizeBefore = tree.host.getAtlasSize();

    auto& large = tree.add({60.f, 60.f, 400.f, 400.f});
    large.shape.setPath(flag<GPUWidgets::Path>().scaled(10.f, 10.f));

    auto& computed = tree.add({10.f, 60.f, 40.f, 40.f});
    computed.shape.setPath(uiFlag());
    computed.shape.setRenderer(PathRenderer::Compute);

    auto image = tree.render();

    check(tree.host.getAtlasSize() > sizeBefore);
    check(holdsFlag(tree, drawn));
    check(sameBytes(
        atlasMask(tree, large),
        directFill(large,
                   Canvas::transformed(canvasFlag(), {.a = 10.0, .d = 10.0}),
                   Canvas::FillRule::nonZero,
                   1.f)));
    check(isRed(image.at(17, 16)) && isRed(image.at(17, 66)));

    tree.host.deviceRestored();
    tree.render();

    check(holdsFlag(tree, drawn), "and a rebuilt device");
};

auto tSetWhilePainting =
    test("PathRenderer/aCanvasPathSetWhilePaintingIsDrawnThatFrame") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {};
    tree.host.setPathRenderer(PathRenderer::Canvas);

    auto& drawn = tree.add({10.f, 10.f, 40.f, 40.f});
    drawn.beforeFill = [&drawn] { drawn.shape.setPath(uiFlag()); };

    auto image = tree.render();

    check(holdsFlag(tree, drawn));
    check(isRed(image.at(17, 16)));
};

auto tSharing = test("PathRenderer/onlyMasksOfOneRendererAreShared") = []
{
    if (!hasDevice())
        return;

    auto sharedWith = [](PathRenderer second)
    {
        auto tree = Tree {};
        tree.host.setPathRenderer(PathRenderer::Canvas);
        tree.add({10.f, 10.f, 40.f, 40.f}).shape.setPath(uiFlag());

        auto& other = tree.add({60.f, 10.f, 40.f, 40.f});
        other.shape.setPath(uiFlag());
        other.shape.setRenderer(second);
        tree.render();

        return tree.host.getLastSharedMaskCount();
    };

    check(sharedWith(PathRenderer::Canvas) == 1);
    check(sharedWith(PathRenderer::Compute) == 0);
};

auto tMeshes = test("PathRenderer/aMeshedShapeStaysAMesh") = []
{
    if (!hasDevice())
        return;

    auto tree = Tree {400.f};
    auto& drawn = tree.add({0.f, 0.f, 400.f, 400.f});
    drawn.shape.setBacking(PathShape::Backing::Automatic);
    drawn.shape.setPath(rect({10.f, 10.f, 380.f, 380.f}));
    tree.render();

    check(drawn.shape.isMeshed());

    tree.host.setPathRenderer(PathRenderer::Canvas);
    tree.render();

    check(drawn.shape.isMeshed());
    check(tree.host.getLastPaintedComponentCount() == 0);
};
} // namespace PathRendererTests
