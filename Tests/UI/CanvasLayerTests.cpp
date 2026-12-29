#include "CanvasPaintFixture.h"

#include <eacp/TestSupport/LogCapture.h>

#include <algorithm>
#include <cmath>
#include <memory>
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
        for (const auto& area: {layerArea, Rect {4.6f, 3.4f, 34.f, 26.f}})
        {
            auto setUp = [&](Scene& s)
            {
                s.layer.setBounds(area);
                s.layer.setTransform(transforms[i]);
            };
            checkScene(Strings::concat("transform ", std::to_string(i)), setUp);
        }
    }
};

auto tRefused = test("CanvasLayer/turnedLayersAreRefusedByName") = []
{
    if (!hasDevice())
        return;

    auto turns = Vector<AffineTransform> {};
    turns.add(AffineTransform::rotation(0.3f));
    turns.add(AffineTransform::skew(0.2f, 0.f));
    turns.add(AffineTransform::scaling(-1.f, 1.f));

    for (const auto& turn: turns)
    {
        auto log = Testing::LogCapture {};
        auto scene = Scene {true};
        scene.layer.setBounds({20.f, 15.f, 20.f, 15.f});
        scene.layer.onPaint = paintOpaque;
        scene.layer.setTransform(turn);

        check(inkedPixels(scene.fixture.render()) == 0);
        scene.content().repaint();
        scene.fixture.render();

        check(log.count("drawLayer of a rotated, sheared or mirrored layer is not "
                        "supported")
              == 1);
    }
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
} // namespace CanvasLayerTests
