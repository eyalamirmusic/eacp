#include "CanvasPaintFixture.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <optional>
#include <string>

using namespace nano;

namespace CanvasLayerTests
{
struct Corner
{
    float position[2];
};
} // namespace CanvasLayerTests

EACP_SHADER_VALUE(CanvasLayerTests::Corner, Float2)

namespace CanvasLayerTests
{
using namespace CanvasPaintTests;
using GPUWidgets::AffineTransform;

namespace
{
// In 8-bit steps: a layer's pixel is rounded to bytes with its opacity and again on
// the canvas, once more than a fill's.
constexpr auto layerTolerance = 2;

// For layers whose edges land on a fraction of a pixel, and for one only scaled up.
constexpr auto swiftShaderTransformTolerance = 11;
constexpr auto swiftShaderScaleTolerance = 4;

// The canvas takes the exact area a rounded corner covers of a pixel, the normal
// renderer a distance from the pixel's centre.
constexpr auto cutTolerance = 26;

const auto sceneBounds = Rect {10.f, 20.f, 60.f, 50.f};
const auto layerArea = Rect {4.f, 3.f, 34.f, 26.f};

// Of many colours and alphas, each fill of its own part.
void paintPatches(UI::Graphics& g)
{
    for (auto row = 0; row < 5; ++row)
    {
        for (auto column = 0; column < 6; ++column)
        {
            g.setColour({(float) column / 5.f,
                         (float) row / 4.f,
                         (float) ((row + column) % 3) / 2.f,
                         (float) (1 + (row * 6 + column) % 7) / 7.f});
            g.fillRect({(float) column * 5.f, (float) row * 5.f, 4.f, 4.f});
        }
    }
}

void paintOpaque(UI::Graphics& g)
{
    g.fillAll({0.9f, 0.8f, 0.3f});
    paintPatches(g);
}

// From the top left of `area`.
Draw paintFrom(const Rect& area, const Draw& paint)
{
    return [=](UI::Graphics& g)
    {
        g.translate(area.x, area.y);
        paint(g);
    };
}

// A component of a host with layers of its own, the later one free to draw the
// earlier.
struct Scene
{
    explicit Scene(bool onCanvas)
        : fixture([](UI::Graphics&) {}, onCanvas)
    {
        fixture.content.setBounds(sceneBounds);
        layer.setBounds(layerArea);
        layer.onPaint = paintPatches;
        fixture.content.draw = [this](UI::Graphics& g) { g.drawLayer(layer); };
    }

    Painted& content() { return fixture.content; }

    Fixture fixture;
    Layer layer {fixture.content};
    Layer other {fixture.content};
};

using SetUp = std::function<void(Scene&)>;

eacp::Graphics::Image renderScene(const SetUp& setUp, float scale, bool onCanvas)
{
    auto scene = Scene {onCanvas};
    setUp(scene);
    return scene.fixture.render(scale);
}

void checkDifference(const eacp::Graphics::Image& expected,
                     const eacp::Graphics::Image& actual,
                     std::string_view name,
                     int allowed = layerTolerance)
{
    check(inkedPixels(expected) > 0, "the scene draws something");

    auto difference = Testing::largestDifference(expected, actual);
    check(difference <= allowed,
          Strings::concat(name, " differs by ", std::to_string(difference)));
}

void checkScene(std::string_view name,
                const SetUp& setUp,
                int allowed = layerTolerance)
{
    for (auto scale: {1.f, 2.f})
        checkDifference(
            renderScene(setUp, scale, false),
            renderScene(setUp, scale, true),
            Strings::concat(name, " at scale ", std::to_string((int) scale)),
            allowed);
}

// A layer with a transform of its own, drawn under the painter's.
struct Slanted
{
    Rect bounds;
    AffineTransform own;
    AffineTransform painters;
    float opacity = 1.f;
    bool isCovered = false;
};

// The normal renderer has no transform of the painter's, so there the layer takes both.
eacp::Graphics::Image renderSlanted(const Slanted& slanted,
                                    const Draw& paint,
                                    float opacity,
                                    float scale,
                                    bool onCanvas)
{
    const auto& [bounds, own, painters, fade, isCovered] = slanted;
    auto both = own.then(AffineTransform::translation(bounds.x, bounds.y))
                    .then(painters)
                    .then(AffineTransform::translation(-bounds.x, -bounds.y));

    auto setUp = [&](Scene& s)
    {
        s.layer.setBounds(bounds);
        s.layer.onPaint = paint;
        s.layer.setOpacity(opacity);
        s.layer.setTransform(onCanvas ? own : both);

        if (onCanvas)
            s.content().draw = [&](UI::Graphics& g)
            {
                g.addTransform(painters);
                g.drawLayer(s.layer);
            };
    };

    return renderScene(setUp, scale, onCanvas);
}

// Leaves out the pixels an edge of the layer crosses and those beside them: only the
// canvas smooths them, and it keeps to the texels of the layer there.
void checkInside(std::string_view name, const Slanted& slanted)
{
    auto fillBlack = [](UI::Graphics& g) { g.fillAll(Color::black()); };
    auto paint =
        paintFrom(slanted.bounds, slanted.isCovered ? paintOpaque : paintPatches);

    for (auto scale: {1.f, 2.f})
    {
        auto render = [&](const Draw& content, float opacity, bool onCanvas)
        { return renderSlanted(slanted, content, opacity, scale, onCanvas); };

        auto expected = render(paint, slanted.opacity, false);
        auto actual = render(paint, slanted.opacity, true);
        auto expectedShape = render(fillBlack, 1.f, false);
        auto actualShape = render(fillBlack, 1.f, true);

        auto isInside = [&](int x, int y)
        {
            for (auto down: {-1, 0, 1})
                for (auto across: {-1, 0, 1})
                    if (expectedShape.at(x + across, y + down).r > 0.f
                        || actualShape.at(x + across, y + down).r > 0.f)
                        return false;

            return true;
        };

        auto inside = 0;
        auto largest = 0;

        for (auto y = 1; y < expected.height() - 1; ++y)
        {
            for (auto x = 1; x < expected.width() - 1; ++x)
            {
                if (!isInside(x, y))
                    continue;

                auto p = expected.at(x, y);
                auto q = actual.at(x, y);
                ++inside;

                for (auto difference: {p.r - q.r, p.g - q.g, p.b - q.b})
                    largest = std::max(
                        largest, (int) std::lround(std::abs(difference) * 255.f));
            }
        }

        auto allowed =
            isOnSwiftShader() ? swiftShaderTransformTolerance : layerTolerance;
        auto where =
            Strings::concat(name, " at scale ", std::to_string((int) scale));
        check(inside > 300, Strings::concat(where, " shows"));
        check(largest <= allowed,
              Strings::concat(where, " differs by ", std::to_string(largest)));
    }
}

struct Wash final : GPU::ShaderProgram
{
    Wash()
    {
        compile();
        setVertices(corners);
    }

    void define() override
    {
        auto position = vertexInput(&Corner::position);
        auto place = varying(position);

        setPosition(float4(position, 0.f, 1.f));
        setFragment(float4(place.x() * 0.3f + 0.3f,
                           place.y() * 0.2f + 0.3f,
                           0.25f + tint * 0.f,
                           place.x() * 0.15f + 0.8f));
    }

    static constexpr Corner corners[] = {
        {{-1.f, -1.f}}, {{1.f, -1.f}}, {{-0.6f, 1.f}}};

    GPU::Uniform<GPU::Float> tint;

    EACP_SHADER(tint)
};

struct WashComponent final : GPUComponent
{
    void render(GPU::Frame& frame) override
    {
        wash.prepare(sampleCount(),
                     false,
                     GPU::PrimitiveTopology::Triangles,
                     GPU::BlendMode::None,
                     GPU::pixelFormatFor(frame.drawableFormat()));

        auto pass = frame.beginPass({{0.1f, 0.2f, 0.3f, 0.4f}});
        pass.draw(wash);
    }

    Wash wash;
};

struct FlatComponent final : GPUComponent
{
    void render(GPU::Frame& frame) override { frame.beginPass({colour}); }

    void update(Threads::FrameTime) override { colour = {0.1f, 0.3f, 0.9f, 0.5f}; }

    Color colour {0.8f, 0.2f, 0.1f, 0.5f};
};

// A layer of a component other than the one that draws it, rendered after the walk
// has passed the drawer.
struct SharedLayer
{
    explicit SharedLayer(bool onCanvas)
    {
        drawer.setPaintedOnCanvas(onCanvas);
        host.root.addAndMakeVisible(drawer);
        host.root.addAndMakeVisible(owner);
        drawer.setBounds(sceneBounds);
        makeLayer(paintPatches);
        drawer.draw = [this](UI::Graphics& g)
        {
            g.setColour(Color::black());
            g.fillRect({0.f, 0.f, 3.f, 3.f});

            if (layer.has_value())
                g.drawLayer(*layer);
        };
    }

    void makeLayer(const Draw& paint)
    {
        layer.emplace(owner);
        layer->setBounds(layerArea);
        layer->onPaint = paint;
    }

    eacp::Graphics::Image render() { return host.renderToImage(1.f); }

    CanvasHost host;
    Painted drawer;
    Component owner;
    std::optional<Layer> layer;
};

using Change = std::function<void(SharedLayer&)>;

// The normal renderer's drawer is told to repaint, the canvas's is not.
void checkChange(
    std::string_view name,
    const Change& change,
    const Change& setUp = [](SharedLayer&) {},
    int allowedOnceChanged = layerTolerance)
{
    auto expected = SharedLayer {false};
    setUp(expected);
    auto before = expected.render();
    change(expected);
    expected.drawer.repaint();
    auto after = expected.render();
    check(Testing::largestDifference(before, after) > layerTolerance,
          Strings::concat(name, " shows"));

    auto actual = SharedLayer {true};
    setUp(actual);
    checkDifference(before, actual.render(), name);
    check(actual.drawer.paints == 1);

    change(actual);
    checkDifference(after,
                    actual.render(),
                    Strings::concat(name, ", changed,"),
                    allowedOnceChanged);
    check(actual.drawer.paints == 2, Strings::concat(name, " repaints once"));

    actual.render();
    check(actual.drawer.paints == 2, Strings::concat(name, " settles"));
    check(actual.host.getLastRenderedLayerCount() == 0);
}
} // namespace

auto tContent = test("CanvasLayer/layersLookAsOnTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    checkScene("translucent", [](Scene&) {});
    checkScene("covered", [](Scene& s) { s.layer.onPaint = paintOpaque; });

    auto faded = [](Scene& s) { s.layer.setOpacity(0.37f); };
    checkScene("faded", faded);

    auto fadedWhole = [](Scene& s)
    {
        s.layer.onPaint = paintOpaque;
        s.layer.setOpacity(0.6f);
    };
    checkScene("covered and faded", fadedWhole);

    auto withText = [](Scene& s)
    {
        s.layer.onPaint = [](UI::Graphics& g)
        {
            g.setColour(Color::black());
            g.setFont({.pointSize = 14.f});
            g.drawText("Layer", Point {1.f, 16.f});
        };
    };
    checkScene("text", withText);
};

auto tPlaces = test("CanvasLayer/fractionalPlacesLandOnTheSamePixels") = []
{
    if (!hasDevice())
        return;

    struct Place
    {
        std::string_view name;
        Rect component;
        Rect layer;
        Point shift;
    };

    const auto inPlace = Point {};

    for (const auto& place: Vector<Place> {
             {"a layer", sceneBounds, {4.3f, 3.7f, 34.2f, 26.4f}, inPlace},
             {"a component", {10.3f, 20.6f, 60.f, 50.f}, layerArea, inPlace},
             {"both", {10.7f, 20.2f, 60.f, 50.f}, {4.6f, 3.4f, 34.f, 26.f}, inPlace},
             {"a shift", sceneBounds, layerArea, {5.3f, 2.2f}},
             {"all",
              {10.7f, 20.2f, 60.f, 50.f},
              {4.6f, 3.4f, 34.f, 26.f},
              {1.6f, 0.4f}},
             {"past the bounds", sceneBounds, {-9.f, -7.f, 90.f, 80.f}, inPlace}})
    {
        auto setUp = [&](Scene& s)
        {
            s.content().setBounds(place.component);
            s.layer.setBounds(place.layer);
            s.content().draw = [&](UI::Graphics& g)
            {
                g.translate(place.shift.x, place.shift.y);
                g.drawLayer(s.layer);
            };
        };
        checkScene(place.name, setUp);
    }
};

auto tTransforms = test("CanvasLayer/movedAndScaledLayersLookTheSame") = []
{
    if (!hasDevice())
        return;

    auto transforms = Vector<AffineTransform> {};
    transforms.add(AffineTransform::translation(7.f, 5.f));
    transforms.add(AffineTransform::translation(3.3f, -1.6f));
    transforms.add(AffineTransform::scaling(1.4f, 1.4f));
    transforms.add(AffineTransform::scaling(0.5f, 0.75f));
    transforms.add(AffineTransform::scaling(1.25f, 0.6f)
                       .then(AffineTransform::translation(2.7f, 9.2f)));

    for (auto i = 0; i < transforms.size(); ++i)
    {
        auto movesWholePixels = i == 0;
        auto allowed = isOnSwiftShader() && !movesWholePixels
                           ? swiftShaderTransformTolerance
                           : layerTolerance;

        for (const auto& area: {layerArea, Rect {4.6f, 3.4f, 34.f, 26.f}})
        {
            auto setUp = [&](Scene& s)
            {
                s.layer.setBounds(area);
                s.layer.setTransform(transforms[i]);
            };
            checkScene(
                Strings::concat("transform ", std::to_string(i)), setUp, allowed);
        }
    }
};

auto tTurns = test("CanvasLayer/quarterTurnedAndMirroredLayersLookTheSame") = []
{
    if (!hasDevice())
        return;

    constexpr auto quarterTurn = std::numbers::pi_v<float> * 0.5f;

    const auto area = Rect {25.f, 22.f, 25.f, 20.f};

    auto checkTurned = [=](std::string_view name, const AffineTransform& turn)
    {
        checkScene(name,
                   [=](Scene& s)
                   {
                       s.layer.setBounds(area);
                       s.layer.onPaint = paintFrom(area, paintPatches);
                       s.layer.setTransform(turn);
                   });
    };

    checkTurned("a quarter turn", AffineTransform::rotation(quarterTurn));
    checkTurned("a turn back", AffineTransform::rotation(-quarterTurn));
    checkTurned("half a turn", AffineTransform::rotation(quarterTurn * 2.f));
    checkTurned("a mirror", AffineTransform::scaling(-1.f, 1.f));
};

auto tSlants = test("CanvasLayer/slantedLayersLookTheSameInside") = []
{
    if (!hasDevice())
        return;

    const auto area = Rect {20.f, 12.f, 32.f, 26.f};
    const auto none = AffineTransform {};
    const auto shear = AffineTransform::skew(0.3f, 0.1f);
    const auto turn = AffineTransform::rotation(0.4f);
    const auto enlarged = AffineTransform::scaling(1.3f, 1.2f).then(turn);
    const auto mirror = AffineTransform::scaling(-1.f, 1.f)
                            .then(AffineTransform::rotation(0.2f))
                            .then(AffineTransform::translation(28.f, 0.f));
    const auto painters = AffineTransform::rotationAbout(0.35f, {30.f, 25.f});

    checkInside("a turn", {area, turn, none});
    checkInside("a shear", {area, shear, none});
    checkInside("an enlarged turn", {area, enlarged, none});
    checkInside("a turned mirror", {area, mirror, none});
    checkInside("the painter's turn", {area, none, painters});
    checkInside("both turns", {area, turn, painters});
    checkInside("a shear, then a turn", {area, shear, painters});
    checkInside("a faded turn", {area, turn, painters, 0.4f});
    checkInside("a covered turn", {area, turn, painters, 0.7f, true});
};

auto tClips = test("CanvasLayer/clipsCutAsOnTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto inRect = [](Scene& s)
    {
        s.content().draw = [&s](UI::Graphics& g)
        {
            g.reduceClipRegion({8.f, 6.f, 15.f, 11.f});
            g.drawLayer(s.layer);
        };
    };
    checkScene("a rect clip", inRect);

    auto inRounded = [](Scene& s, const std::function<void(UI::Graphics&)>& paint)
    {
        s.layer.onPaint = paint;
        s.content().draw = [&s](UI::Graphics& g)
        {
            g.reduceClipRegion({8.f, 6.f, 25.f, 21.f}, CornerRadii::all(7.f));
            g.drawLayer(s.layer);
        };
    };
    auto patches = [&](Scene& s) { inRounded(s, paintOpaque); };
    auto black = [&](Scene& s)
    { inRounded(s, [](UI::Graphics& g) { g.fillAll(Color::black()); }); };

    auto isCut = [](const Color& onWhite)
    { return onWhite.r > 0.001f && onWhite.r < 0.999f; };

    for (auto scale: {1.f, 2.f})
    {
        auto expected = renderScene(patches, scale, false);
        auto actual = renderScene(patches, scale, true);
        auto expectedShape = renderScene(black, scale, false);
        auto actualShape = renderScene(black, scale, true);
        auto whole = 0;
        auto atCuts = 0;

        check(inkedPixels(expectedShape) > 0);

        for (auto y = 0; y < expected.height(); ++y)
        {
            for (auto x = 0; x < expected.width(); ++x)
            {
                auto p = expected.at(x, y);
                auto q = actual.at(x, y);
                auto largest = std::max(
                    {std::abs(p.r - q.r), std::abs(p.g - q.g), std::abs(p.b - q.b)});
                auto isAtCut =
                    isCut(expectedShape.at(x, y)) || isCut(actualShape.at(x, y));
                auto& kind = isAtCut ? atCuts : whole;
                kind = std::max(kind, (int) std::lround(largest * 255.f));
            }
        }

        check(whole <= layerTolerance,
              Strings::concat("a rounded clip differs by ", std::to_string(whole)));
        check(atCuts <= cutTolerance,
              Strings::concat("at cuts by ", std::to_string(atCuts)));
    }
};

auto tPiled = test("CanvasLayer/layersPileUpInCallOrder") = []
{
    if (!hasDevice())
        return;

    auto overEachOther = [](Scene& s)
    {
        s.layer.setOpacity(0.7f);
        s.other.setBounds({14.f, 9.f, 40.f, 30.f});
        s.other.setOpacity(0.5f);
        s.other.onPaint = paintOpaque;
        s.content().draw = [&s](UI::Graphics& g)
        {
            g.setColour({0.2f, 0.5f, 0.8f});
            g.fillRect({0.f, 0.f, 30.f, 30.f});
            g.drawLayer(s.layer);
            g.setColour({0.8f, 0.1f, 0.1f, 0.5f});
            g.fillRect({10.f, 5.f, 30.f, 9.f});
            g.drawLayer(s.other);
        };
    };

    // Each translucent pixel can add to the rounding of those below.
    constexpr auto pileTolerance = 3;
    checkScene("over each other", overEachOther, pileTolerance);

    auto withinEachOther = [](Scene& s)
    {
        s.other.setBounds({2.f, 2.f, 50.f, 40.f});
        s.other.setOpacity(0.8f);
        s.other.onPaint = [&s](UI::Graphics& g)
        {
            g.setColour({0.2f, 0.5f, 0.8f, 0.5f});
            g.fillRect({0.f, 0.f, 20.f, 20.f});
            g.drawLayer(s.layer);
        };
        s.content().draw = [&s](UI::Graphics& g) { g.drawLayer(s.other); };
    };
    checkScene("within each other", withinEachOther);
};

auto tOwnPass = test("CanvasLayer/onRenderLayersLookTheSame") = []
{
    if (!hasDevice())
        return;

    for (auto samples: {1, 4})
    {
        auto wash = Wash {};
        auto setUp = [&](Scene& s)
        {
            s.layer.setSampleCount(samples);
            s.layer.onRender = [&](GPU::RenderPass& pass, const Rect&)
            {
                wash.prepare(samples,
                             false,
                             GPU::PrimitiveTopology::Triangles,
                             GPU::BlendMode::None,
                             s.layer.getColorFormat());
                pass.draw(wash);
            };
        };
        checkScene(Strings::concat(std::to_string(samples), " samples"), setUp);
    }
};

auto tGPUComponent = test("CanvasLayer/aGPUComponentShowsItsFrame") = []
{
    if (!hasDevice())
        return;

    for (auto isTransparent: {false, true})
    {
        for (auto scale: {1.f, 2.f})
        {
            auto render = [&](bool onCanvas)
            {
                auto host = CanvasHost {};
                auto content = WashComponent {};
                content.setTransparent(isTransparent);
                content.setOpacity(0.8f);
                content.setPaintedOnCanvas(onCanvas);
                host.root.addAndMakeVisible(content);
                content.setBounds(sceneBounds);
                return host.renderToImage(scale);
            };
            checkDifference(render(false),
                            render(true),
                            isTransparent ? "transparent" : "opaque");
        }
    }
};

auto tChild = test("CanvasLayer/aChildsLayerIsDrawnToo") = []
{
    if (!hasDevice())
        return;

    auto render = [](bool onCanvas)
    {
        auto scene = Scene {onCanvas};
        auto child = Component {};
        scene.content().addAndMakeVisible(child);
        child.setBounds({0.f, 0.f, 30.f, 30.f});

        auto layer = Layer {child};
        layer.setBounds(layerArea);
        layer.onPaint = paintPatches;
        scene.content().draw = [&](UI::Graphics& g) { g.drawLayer(layer); };
        return scene.fixture.render();
    };
    checkDifference(render(false), render(true), "a child's");
};

auto tBlendModes = test("CanvasLayer/aSolidLayerBlendsAsAFill") = []
{
    if (!hasDevice())
        return;

    const auto colour = Color {0.2f, 0.6f, 1.f};

    for (auto mode: {BlendMode::multiply,
                     BlendMode::copy,
                     BlendMode::destinationOut,
                     BlendMode::sourceIn,
                     BlendMode::luminosity})
    {
        auto drawWith = [&](bool asLayer)
        {
            auto setUp = [&](Scene& s)
            {
                s.layer.onPaint = [&](UI::Graphics& g) { g.fillAll(colour); };
                s.content().draw = [&s, asLayer, mode, colour](UI::Graphics& g)
                {
                    g.setColour({0.9f, 0.5f, 0.1f});
                    g.fillRect({0.f, 0.f, 25.f, 25.f});
                    g.setBlendMode(mode);
                    g.setColour(colour);

                    if (asLayer)
                        g.drawLayer(s.layer);
                    else
                        g.fillRect(layerArea);
                };
            };
            return renderScene(setUp, 1.f, true);
        };
        checkDifference(drawWith(false),
                        drawWith(true),
                        Strings::concat("mode ", std::to_string((int) mode)),
                        routeTolerance);
    }
};

auto tSameFrame = test("CanvasLayer/aLayerUpdatedInTheFrameShowsItsNewContent") = []
{
    if (!hasDevice())
        return;

    auto render = [](bool onCanvas)
    {
        auto scene = Scene {onCanvas};
        scene.fixture.render();
        scene.layer.onPaint = paintOpaque;
        scene.layer.setDirty();
        auto same = scene.fixture.render();

        scene.layer.setBounds({1.f, 2.f, 55.f, 45.f});
        return Array {same, scene.fixture.render()};
    };
    auto expected = render(false);
    auto actual = render(true);

    checkDifference(expected[0], actual[0], "other content");
    checkDifference(expected[1], actual[1], "a larger layer");
};

auto tDestroyed = test("CanvasLayer/aLayerDestroyedOnceDrawnStillShows") = []
{
    if (!hasDevice())
        return;

    auto scene = Scene {true};
    auto brief = std::optional<Layer> {};
    brief.emplace(scene.content());
    brief->setBounds(layerArea);
    brief->onPaint = paintOpaque;
    scene.content().draw = [&](UI::Graphics& g)
    {
        if (brief.has_value())
            g.drawLayer(*brief);
    };
    auto expected = scene.fixture.render();

    scene.content().draw = [&](UI::Graphics& g)
    {
        if (!brief.has_value())
            return;

        g.drawLayer(*brief);
        brief.reset();
    };
    scene.content().repaint();
    checkDifference(expected, scene.fixture.render(), "a destroyed layer", 0);

    check(inkedPixels(scene.fixture.render()) == 0, "gone with the next paint");
};

auto tAhead = test("CanvasLayer/paintedAheadOfTheFrameLayersAreThisFrames") = []
{
    if (!hasDevice())
        return;

    auto render = [](bool onCanvas, bool isDestroyed)
    {
        auto scene = Scene {onCanvas};
        auto owner = Component {};
        scene.content().addAndMakeVisible(owner);

        auto layer = std::optional<Layer> {};
        layer.emplace(owner);
        layer->setBounds(layerArea);
        layer->onPaint = paintPatches;
        scene.content().draw = [&](UI::Graphics& g)
        {
            g.setColour(Color::black());
            g.fillRect({0.f, 0.f, 3.f, 3.f});

            if (layer.has_value())
                g.drawLayer(*layer);
        };
        scene.fixture.render();

        scene.content().repaint();
        scene.fixture.host.paintDirtyComponents();
        check(scene.content().paints == 2);

        if (isDestroyed)
        {
            layer.reset();
            scene.content().repaint();
        }
        else
        {
            layer->setBounds({1.f, 2.f, 55.f, 45.f});
            layer->onPaint = paintOpaque;

            // What the normal renderer recorded is the bounds the layer had.
            if (!onCanvas)
                scene.content().repaint();
        }

        auto image = scene.fixture.render();
        check(scene.content().paints == 3);

        scene.fixture.render();
        check(scene.content().paints == 3, "painted again just the once");
        return image;
    };

    checkDifference(render(false, false), render(true, false), "a resized layer");
    checkDifference(render(false, true), render(true, true), "a destroyed layer");
};

auto tCaptured = test("CanvasLayer/aCapturedCanvasDrawsLayersToo") = []
{
    if (!hasDevice())
        return;

    for (auto scale: {1.f, 2.f})
    {
        auto render = [&](bool onCanvas)
        {
            auto scene = Scene {false};
            auto inner = Painted {};
            inner.setPaintedOnCanvas(onCanvas);
            scene.content().addAndMakeVisible(inner);
            inner.setBounds({5.f, 5.f, 45.f, 40.f});

            auto drawn = Layer {inner};
            drawn.setBounds(layerArea);
            drawn.onPaint = paintPatches;
            inner.draw = [&](UI::Graphics& g) { g.drawLayer(drawn); };

            scene.layer.setBounds({0.f, 0.f, 60.f, 50.f});
            scene.layer.setContent(&inner);
            scene.layer.setOpacity(0.9f);
            auto first = scene.fixture.render(scale);

            drawn.onPaint = paintOpaque;
            drawn.setDirty();
            return Array {first, scene.fixture.render(scale)};
        };
        auto expected = render(false);
        auto actual = render(true);

        checkDifference(expected[0], actual[0], "captured");
        checkDifference(expected[1], actual[1], "captured and updated");
    }
};

auto tNotReady = test("CanvasLayer/aLayerWithNothingToShowDrawsNothing") = []
{
    if (!hasDevice())
        return;

    auto inkOf = [](const SetUp& setUp)
    { return inkedPixels(renderScene(setUp, 1.f, true)); };

    check(inkOf([](Scene&) {}) > 0);
    check(inkOf([](Scene& s) { s.layer.setOpacity(0.f); }) == 0);
    check(inkOf([](Scene& s) { s.layer.setBounds({4.f, 3.f, 0.f, 20.f}); }) == 0);
    check(inkOf([](Scene& s)
                { s.layer.setTransform(AffineTransform::scaling(0.f, 1.f)); })
          == 0);

    auto dirtied = [](Scene& s)
    {
        s.content().draw = [&s](UI::Graphics& g)
        {
            s.layer.setDirty();
            g.drawLayer(s.layer);
        };
    };
    check(inkOf(dirtied) == 0, "dirty again by the time it is drawn");

    auto stray = Component {};
    auto unrendered = Layer {stray};
    unrendered.setBounds(layerArea);
    auto offTree = [&](Scene& s)
    { s.content().draw = [&](UI::Graphics& g) { g.drawLayer(unrendered); }; };
    check(inkOf(offTree) == 0, "of a component no host shows");
};

auto tChanged = test("CanvasLayer/aChangedLayerRepaintsWhatDrewIt") = []
{
    if (!hasDevice())
        return;

    auto content = [](SharedLayer& s)
    {
        s.layer->onPaint = paintOpaque;
        s.layer->setDirty();
    };
    checkChange("content", content);
    checkChange("opacity", [](SharedLayer& s) { s.layer->setOpacity(0.4f); });

    auto move = [](SharedLayer& s)
    { s.layer->setTransform(AffineTransform::translation(9.f, 6.f)); };
    checkChange("a move", move);

    auto scale = [](SharedLayer& s)
    { s.layer->setTransform(AffineTransform::scaling(1.4f, 1.4f)); };
    checkChange(
        "a scale",
        scale,
        [](SharedLayer&) {},
        isOnSwiftShader() ? swiftShaderScaleTolerance : layerTolerance);

    checkChange("size",
                [](SharedLayer& s) { s.layer->setBounds({1.f, 2.f, 20.f, 45.f}); });
    checkChange("no size",
                [](SharedLayer& s) { s.layer->setBounds({4.f, 3.f, 0.f, 20.f}); });
    checkChange("deletion", [](SharedLayer& s) { s.layer.reset(); });
    checkChange("another in its place",
                [](SharedLayer& s) { s.makeLayer(paintOpaque); });
};

auto tCapturedContentChanged =
    test("CanvasLayer/aCapturedComponentRepaintedRepaintsWhatDrewItsLayer") = []
{
    if (!hasDevice())
        return;

    auto captured = Painted {paintPatches};

    auto setUp = [&](SharedLayer& s)
    {
        captured.draw = paintPatches;
        captured.repaint();
        s.owner.addAndMakeVisible(captured);
        captured.setBounds(layerArea);
        s.layer->setContent(&captured);
    };
    auto change = [&](SharedLayer&)
    {
        captured.draw = paintOpaque;
        captured.repaint();
    };
    checkChange("captured content", change, setUp);
};

auto tSampleCount = test("CanvasLayer/anotherSampleCountRepaintsWhatDrewIt") = []
{
    if (!hasDevice())
        return;

    auto wash = Wash {};

    auto setUp = [&](SharedLayer& s)
    {
        s.layer->onRender = [&](GPU::RenderPass& pass, const Rect&)
        {
            wash.prepare(s.layer->getSampleCount(),
                         false,
                         GPU::PrimitiveTopology::Triangles,
                         GPU::BlendMode::None,
                         s.layer->getColorFormat());
            pass.draw(wash);
        };
    };
    checkChange(
        "samples", [](SharedLayer& s) { s.layer->setSampleCount(4); }, setUp);
};

auto tGPUFrames = test("CanvasLayer/aGPUComponentsNewFrameRepaintsWhatDrewIt") = []
{
    if (!hasDevice())
        return;

    auto render = [](bool onCanvas)
    {
        auto scene = SharedLayer {onCanvas};
        auto gpu = FlatComponent {};
        gpu.setTransparent(true);
        gpu.setContinuous(true);
        scene.host.root.addAndMakeVisible(gpu);
        gpu.setBounds({0.f, 0.f, 20.f, 15.f});
        scene.drawer.draw = [&](UI::Graphics& g) { g.drawLayer(gpu.getLayer()); };

        auto images = Vector<eacp::Graphics::Image> {};
        auto renderNext = [&](int paints)
        {
            if (!onCanvas)
                scene.drawer.repaint();

            images.add(scene.render());

            if (onCanvas)
                check(scene.drawer.paints == paints,
                      Strings::concat("painted ", std::to_string(paints)));
        };

        renderNext(1);
        scene.host.advanceAnimations(0.1);
        renderNext(2);
        gpu.setContinuous(false);
        gpu.setTransparent(false);
        renderNext(3);
        gpu.setTransparent(false);
        renderNext(3);
        gpu.setBounds({0.f, 0.f, 30.f, 25.f});
        renderNext(4);
        renderNext(4);
        return images;
    };
    auto expected = render(false);
    auto actual = render(true);

    for (auto i = 0; i < expected.size(); ++i)
        checkDifference(
            expected[i], actual[i], Strings::concat("frame ", std::to_string(i)));

    check(Testing::largestDifference(expected[0], expected[1]) > layerTolerance);
    check(Testing::largestDifference(expected[1], expected[2]) > layerTolerance);
    check(Testing::largestDifference(expected[3], expected[4]) > layerTolerance);
};

auto tOwnGPULayer =
    test("CanvasLayer/fadingAGPUComponentOnACanvasRendersNoNewFrame") = []
{
    if (!hasDevice())
        return;

    auto render = [](bool onCanvas)
    {
        auto host = CanvasHost {};
        auto gpu = FlatComponent {};
        gpu.setPaintedOnCanvas(onCanvas);
        host.root.addAndMakeVisible(gpu);
        gpu.setBounds(sceneBounds);
        host.renderToImage(1.f);
        gpu.setOpacity(0.3f);

        auto image = host.renderToImage(1.f);
        check(gpu.getRenderCount() == 1);
        return image;
    };
    checkDifference(render(false), render(true), "a faded component");
};

auto tUnchanged = test("CanvasLayer/anUnchangedLayerRepaintsNothing") = []
{
    if (!hasDevice())
        return;

    auto scene = SharedLayer {true};
    scene.layer->setOpacity(0.5f);
    scene.render();

    scene.layer->setOpacity(0.5f);
    scene.layer->setTransform({});
    scene.layer->setBounds(layerArea);
    check(!scene.drawer.needsRepaint());

    for (auto i = 0; i < 3; ++i)
    {
        scene.render();
        check(scene.host.getLastRenderedLayerCount() == 0);
    }
    check(scene.drawer.paints == 1);

    scene.drawer.repaint();
    scene.render();
    check(scene.host.getLastRenderedLayerCount() == 1, "the canvas's own alone");
    scene.render();
    check(scene.drawer.paints == 2);
};

auto tStopped = test("CanvasLayer/aLayerNoLongerDrawnRepaintsNothing") = []
{
    if (!hasDevice())
        return;

    auto scene = SharedLayer {true};
    scene.render();

    scene.drawer.draw = [](UI::Graphics& g) { g.fillAll(Color::black()); };
    scene.drawer.repaint();
    scene.render();
    check(scene.drawer.paints == 2);

    scene.layer->setOpacity(0.5f);
    scene.layer->setDirty();
    scene.render();
    scene.layer.reset();
    scene.render();
    check(scene.drawer.paints == 2);
};

auto tSharedByTwo = test("CanvasLayer/everyComponentThatDrewTheLayerRepaints") = []
{
    if (!hasDevice())
        return;

    auto render = [](bool onCanvas)
    {
        auto scene = SharedLayer {onCanvas};
        auto second = Painted {scene.drawer.draw};
        second.setPaintedOnCanvas(onCanvas);
        scene.host.root.addAndMakeVisible(second);
        second.setBounds({35.f, 45.f, 40.f, 30.f});
        scene.render();

        scene.layer->onPaint = paintOpaque;
        scene.layer->setDirty();
        auto both = scene.render();

        if (onCanvas)
            check(scene.drawer.paints == 2 && second.paints == 2);

        scene.drawer.draw = [](UI::Graphics&) {};
        scene.drawer.repaint();
        scene.layer->setOpacity(0.5f);
        auto one = scene.render();

        if (onCanvas)
            check(scene.drawer.paints == 3 && second.paints == 3);

        return Array {both, one};
    };
    auto expected = render(false);
    auto actual = render(true);

    checkDifference(expected[0], actual[0], "drawn by both");
    checkDifference(expected[1], actual[1], "drawn by one");
};

auto tDeletionOrders = test("CanvasLayer/deletedInAnyOrder") = []
{
    if (!hasDevice())
        return;

    auto touch = [](Layer& layer)
    {
        layer.setOpacity(0.2f);
        layer.setTransform(AffineTransform::translation(1.f, 1.f));
        layer.setDirty();
    };

    auto makeDrawer = [](const Layer& layer)
    {
        auto drawer = std::make_unique<Painted>([&layer](UI::Graphics& g)
                                                { g.drawLayer(layer); });
        drawer->setPaintedOnCanvas(true);
        drawer->setBounds(sceneBounds);
        return drawer;
    };

    {
        auto scene = SharedLayer {true};
        auto drawer = makeDrawer(*scene.layer);
        scene.host.root.addAndMakeVisible(*drawer);
        scene.render();
        drawer.reset();
        touch(*scene.layer);
        scene.render();
        check(scene.drawer.paints == 2, "the drawer first");
    }

    {
        auto scene = SharedLayer {true};
        scene.render();
        scene.drawer.setPaintedOnCanvas(false);
        touch(*scene.layer);
        scene.render();
        check(scene.drawer.paints == 2, "the canvas first");
    }

    for (auto isLayerNext: {true, false})
    {
        auto host = std::make_unique<CanvasHost>();
        auto owner = Component {};
        auto layer = std::make_unique<Layer>(owner);
        layer->setBounds(layerArea);
        layer->onPaint = paintPatches;
        auto drawer = makeDrawer(*layer);
        host->root.addAndMakeVisible(owner);
        host->root.addAndMakeVisible(*drawer);
        host->renderToImage(1.f);
        check(drawer->paints == 1);

        host.reset();
        touch(*layer);
        check(drawer->needsRepaint(), "the host first");

        if (isLayerNext)
            layer.reset();
        else
            drawer.reset();
    }
};

auto tDetached = test("CanvasLayer/aChangeWhileOutOfTheTreeShowsOnceBack") = []
{
    if (!hasDevice())
        return;

    auto render = [](bool onCanvas)
    {
        auto scene = SharedLayer {onCanvas};
        scene.render();
        scene.host.root.removeChildComponent(scene.drawer);
        scene.layer->setOpacity(0.4f);
        scene.render();
        scene.host.root.addAndMakeVisible(scene.drawer);
        auto returned = scene.render();

        scene.drawer.setVisible(false);
        scene.layer->setOpacity(0.8f);
        scene.render();
        scene.drawer.setVisible(true);
        return Array {returned, scene.render()};
    };
    auto expected = render(false);
    auto actual = render(true);

    checkDifference(expected[0], actual[0], "added again");
    checkDifference(expected[1], actual[1], "shown again");
};

auto tCapturedOrders = test("CanvasLayer/aCapturedCanvasFollowsTheLayersItDrew") = []
{
    if (!hasDevice())
        return;

    for (auto isRenderedFirst: {true, false})
    {
        auto render = [&](bool onCanvas)
        {
            auto host = CanvasHost {};
            auto owner = Component {};
            auto group = Painted {};

            if (isRenderedFirst)
                host.root.addAndMakeVisible(owner);

            host.root.addAndMakeVisible(group);

            if (!isRenderedFirst)
                host.root.addAndMakeVisible(owner);

            auto drawn = Layer {owner};
            drawn.setBounds(layerArea);
            drawn.onPaint = paintPatches;

            auto inner = Painted {[&](UI::Graphics& g) { g.drawLayer(drawn); }};
            inner.setPaintedOnCanvas(onCanvas);
            group.addAndMakeVisible(inner);
            group.setBounds(sceneBounds);
            inner.setBounds({5.f, 5.f, 45.f, 40.f});

            auto capture = Layer {group};
            capture.setBounds({0.f, 0.f, 60.f, 50.f});
            capture.setContent(&inner);
            group.draw = [&](UI::Graphics& g) { g.drawLayer(capture); };

            auto renderSettled = [&]
            {
                if (!isRenderedFirst)
                {
                    host.renderToImage(1.f);

                    if (!onCanvas)
                        inner.repaint();
                }

                return host.renderToImage(1.f);
            };
            auto first = renderSettled();

            drawn.onPaint = paintOpaque;
            drawn.setDirty();

            if (!onCanvas)
                inner.repaint();

            auto content = renderSettled();

            drawn.setOpacity(0.5f);

            if (!onCanvas)
                inner.repaint();

            auto faded = renderSettled();

            auto paints = inner.paints;
            host.renderToImage(1.f);
            check(inner.paints == paints);
            check(host.getLastRenderedLayerCount() == 0, "settled");
            return Array {first, content, faded};
        };
        auto expected = render(false);
        auto actual = render(true);
        auto order = isRenderedFirst ? "first" : "last";

        for (auto i = 0; i < expected.size(); ++i)
            checkDifference(
                expected[i],
                actual[i],
                Strings::concat("rendered ", order, " ", std::to_string(i)));
    }
};

auto tChangedInPaint = test("CanvasLayer/aChangeFromAPaintShowsOnTheNextFrame") = []
{
    if (!hasDevice())
        return;

    auto render = [](bool onCanvas, bool isDrawersChild)
    {
        auto scene = SharedLayer {onCanvas};
        auto changer =
            Painted {[&](UI::Graphics&) { scene.layer->setOpacity(0.4f); }};
        auto& parent = isDrawersChild ? scene.drawer : scene.host.root;
        parent.addAndMakeVisible(changer);
        changer.setBounds({0.f, 0.f, 5.f, 5.f});
        scene.render();
        auto image = scene.render();

        if (onCanvas)
            check(scene.drawer.paints == 2);

        scene.render();
        check(scene.drawer.paints <= 2);
        return image;
    };
    checkDifference(render(false, false), render(true, false), "from a sibling's");
    checkDifference(render(false, true), render(true, true), "from a child's");
};

auto tChangedInOwnPaint =
    test("CanvasLayer/aChangeFromTheDrawersOwnPaintShowsOnTheNextFrame") = []
{
    if (!hasDevice())
        return;

    auto render = [](bool onCanvas)
    {
        auto scene = SharedLayer {onCanvas};
        auto nested = Component {};
        scene.host.root.addAndMakeVisible(nested);
        nested.setBounds(sceneBounds);
        nested.addAndMakeVisible(scene.drawer);

        scene.drawer.draw = [&](UI::Graphics& g)
        {
            g.drawLayer(*scene.layer);
            scene.layer->setOpacity(0.4f);
        };
        scene.render();
        auto image = scene.render();

        if (onCanvas)
            check(scene.drawer.paints == 2);

        scene.render();
        check(scene.drawer.paints <= 2);
        return image;
    };
    checkDifference(render(false), render(true), "faded from its own paint");
};

auto tAheadOnce = test("CanvasLayer/paintedAheadOfTheFrameJustTheOnce") = []
{
    if (!hasDevice())
        return;

    auto scene = SharedLayer {true};
    auto expected = scene.render();

    scene.drawer.repaint();
    check(scene.host.paintDirtyComponents() == 1);
    checkDifference(expected, scene.render(), "painted ahead", 0);
    check(scene.drawer.paints == 2);
};
} // namespace CanvasLayerTests
