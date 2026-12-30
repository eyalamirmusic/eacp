#include "CanvasPaintFixture.h"

#include <eacp/TestSupport/LogCapture.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

using namespace nano;

namespace CanvasTransparencyLayerTests
{
using namespace eacp;
using namespace eacp::UI;
using CanvasPaintTests::Draw;
using CanvasPaintTests::Fixture;
using CanvasPaintTests::inkedPixels;
using TransparencyLayer = UI::Graphics::ScopedTransparencyLayer;

namespace
{
constexpr auto notANumber = std::numeric_limits<float>::quiet_NaN();
constexpr auto infinity = std::numeric_limits<float>::infinity();

const auto yellow = Color {1.f, 1.f, 0.f};
const auto cyan = Color {0.f, 1.f, 1.f};

// In 8-bit steps: half of 255 rounds either way.
constexpr auto halfTolerance = 1;

// The canvas rounds each of two halvings, and the host the blend.
constexpr auto quarterTolerance = 2;

// At a point of the component, for a render at a scale of 1.
Color pixelOf(const eacp::Graphics::Image& image, int x, int y)
{
    return image.at(10 + x, 20 + y);
}

bool isRgb(const Color& pixel, int r, int g, int b, int tolerance = 0)
{
    return Testing::isNearRgb8(pixel, r, g, b, tolerance);
}

bool hasColour(const UI::Graphics& g, const Color& colour)
{
    return Testing::isNearColor(g.getColour(), colour, 0.f);
}

void fillBox(UI::Graphics& g, const Rect& box, const Color& colour)
{
    g.setColour(colour);
    g.fillRect(box);
}

// How far `faded` is from `opaque` blended over white at `opacity`.
int differenceFromFaded(const eacp::Graphics::Image& opaque,
                        const eacp::Graphics::Image& faded,
                        float opacity)
{
    auto largest = 0.f;
    auto fade = [&](float channel) { return 1.f + (channel - 1.f) * opacity; };

    for (auto y = 0; y < opaque.height(); ++y)
    {
        for (auto x = 0; x < opaque.width(); ++x)
        {
            auto from = opaque.at(x, y);
            auto to = faded.at(x, y);
            largest = std::max({largest,
                                std::abs(fade(from.r) - to.r),
                                std::abs(fade(from.g) - to.g),
                                std::abs(fade(from.b) - to.b)});
        }
    }

    return (int) std::lround(largest * 255.f);
}

void checkGroupsAsOneImage(std::string_view name, Fixture& fixture)
{
    const auto draw = fixture.content.draw;

    auto renderAt = [&](float opacity, float scale)
    {
        fixture.content.draw = [&](UI::Graphics& g)
        {
            auto group = TransparencyLayer {g, opacity};
            draw(g);
        };
        fixture.content.repaint();
        return fixture.render(scale);
    };

    for (auto scale: {1.f, 2.f})
    {
        fixture.content.draw = draw;
        fixture.content.repaint();
        auto direct = fixture.render(scale);
        check(inkedPixels(direct) > 0, name);

        auto whole = Testing::largestDifference(direct, renderAt(1.f, scale));
        auto half = differenceFromFaded(direct, renderAt(0.5f, scale), 0.5f);

        check(whole == 0,
              Strings::concat(name, " whole differs by ", std::to_string(whole)));
        check(half <= quarterTolerance,
              Strings::concat(name, " at half differs by ", std::to_string(half)));
    }
}
} // namespace

auto tGroup = test("CanvasTransparencyLayer/overlapsDoNotShow") = []
{
    if (!hasDevice())
        return;

    auto draw = [](UI::Graphics& g)
    {
        {
            auto group = TransparencyLayer {g, 0.5f};
            fillBox(g, {0.f, 0.f, 20.f, 20.f}, red);
            fillBox(g, {10.f, 0.f, 20.f, 20.f}, blue);
        }

        fillBox(g, {0.f, 20.f, 40.f, 10.f}, green);
    };

    auto image = Fixture {draw}.render();
    check(isRgb(pixelOf(image, 5, 5), 255, 128, 128, halfTolerance));
    check(isRgb(pixelOf(image, 15, 5), 128, 128, 255, halfTolerance));
    check(isRgb(pixelOf(image, 25, 5), 128, 128, 255, halfTolerance));
    check(isRgb(pixelOf(image, 35, 5), 255, 255, 255));
    check(isRgb(pixelOf(image, 5, 25), 0, 255, 0), "the opacity ends with it");
};

auto tGroupBlend = test("CanvasTransparencyLayer/theBlendModeIsTheGroups") = []
{
    if (!hasDevice())
        return;

    auto draw = [](UI::Graphics& g)
    {
        g.fillAll(red);
        g.setBlendMode(UI::BlendMode::multiply);

        {
            auto group = TransparencyLayer {g};
            fillBox(g, {0.f, 0.f, 20.f, 10.f}, cyan);
            fillBox(g, {10.f, 0.f, 20.f, 10.f}, yellow);
            g.setBlendMode(UI::BlendMode::clear);
            fillBox(g, {0.f, 0.f, 5.f, 10.f}, cyan);
        }

        fillBox(g, {0.f, 20.f, 40.f, 10.f}, green);
    };

    auto image = Fixture {draw}.render();
    check(isRgb(pixelOf(image, 2, 5), 255, 0, 0), "cleared in the layer alone");
    check(isRgb(pixelOf(image, 7, 5), 0, 0, 0), "the group multiplies");
    check(isRgb(pixelOf(image, 15, 5), 255, 0, 0), "normal inside");
    check(isRgb(pixelOf(image, 25, 5), 255, 0, 0));
    check(isRgb(pixelOf(image, 5, 15), 255, 0, 0));
    check(isRgb(pixelOf(image, 5, 25), 0, 0, 0), "multiply is back");
};

auto tBounds = test("CanvasTransparencyLayer/boundsAndTheOuterClipCutIt") = []
{
    if (!hasDevice())
        return;

    auto inked = [](const Rect& bounds, const Rect& clip)
    {
        auto draw = [&](UI::Graphics& g)
        {
            g.reduceClipRegion(clip);
            g.translate(3.f, 2.f);
            auto group = TransparencyLayer {g, bounds, 0.5f};
            g.setColour(red);
            g.fillRect({-50.f, -50.f, 200.f, 200.f});
        };

        return inkedPixels(Fixture {draw}.render());
    };

    const auto everything = Rect {0.f, 0.f, 40.f, 30.f};
    const auto box = Rect {2.f, 3.f, 10.f, 10.f};

    check(inked(box, everything) == 100);
    check(inked({2.5f, 3.5f, 9.f, 9.f}, everything) == 100, "whole pixels");
    check(inked(box, {0.f, 0.f, 10.f, 30.f}) == 50);
    check(inked({-90.f, -90.f, 300.f, 300.f}, everything) == 1200);
    check(inked({60.f, 0.f, 10.f, 10.f}, everything) == 0);

    auto placed = [&](UI::Graphics& g)
    {
        g.translate(3.f, 2.f);

        {
            auto group = TransparencyLayer {g, box};
            auto inside = g.getClipBounds();
            check(isNear(inside.x, 2.f) && isNear(inside.w, 10.f));
            g.fillAll(red);
        }

        check(isNear(g.getClipBounds().w, 40.f));
        fillBox(g, {-3.f, -2.f, 5.f, 5.f}, blue);
    };

    auto image = Fixture {placed}.render();
    check(isRgb(pixelOf(image, 5, 5), 255, 0, 0));
    check(isRgb(pixelOf(image, 14, 14), 255, 0, 0));
    check(isRgb(pixelOf(image, 15, 15), 255, 255, 255));
    check(isRgb(pixelOf(image, 4, 4), 0, 0, 255), "the bounds end with the layer");
};

auto tRoundedClips =
    test("CanvasTransparencyLayer/roundedClipsCutOnceAndStayIn") = []
{
    if (!hasDevice())
        return;

    const auto everything = Rect {0.f, 0.f, 40.f, 30.f};
    const auto radii = CornerRadii::all(12.f);

    auto clippedInside = [&](UI::Graphics& g)
    {
        {
            auto group = TransparencyLayer {g};
            g.reduceClipRegion(everything, radii);
            g.fillAll(red);
        }

        fillBox(g, {38.f, 0.f, 2.f, 2.f}, blue);
        check(!g.hasClipShape());
    };

    auto image = Fixture {clippedInside}.render();
    check(isRgb(pixelOf(image, 0, 0), 255, 255, 255), "cut inside");
    check(isRgb(pixelOf(image, 20, 15), 255, 0, 0));
    check(isRgb(pixelOf(image, 39, 0), 0, 0, 255), "not cut after");

    auto direct = [&](UI::Graphics& g)
    {
        g.reduceClipRegion(everything, radii);
        g.fillAll(red);
    };
    auto grouped = [&](UI::Graphics& g)
    {
        g.reduceClipRegion(everything, radii);
        auto group = TransparencyLayer {g};
        g.fillAll(red);
    };

    auto difference = Testing::largestDifference(Fixture {direct}.render(),
                                                 Fixture {grouped}.render());
    check(difference <= 1,
          Strings::concat("the outer clip differs by ", std::to_string(difference)));
};

auto tNested = test("CanvasTransparencyLayer/layersNest") = []
{
    if (!hasDevice())
        return;

    auto draw = [](UI::Graphics& g)
    {
        {
            auto outer = TransparencyLayer {g, 0.5f};
            fillBox(g, {0.f, 0.f, 20.f, 20.f}, red);

            {
                auto inner = TransparencyLayer {g, {10.f, 0.f, 20.f, 20.f}, 0.5f};
                g.fillAll(blue);
            }

            fillBox(g, {0.f, 10.f, 40.f, 10.f}, green);
        }

        fillBox(g, {0.f, 20.f, 40.f, 10.f}, green);
    };

    auto image = Fixture {draw}.render();
    check(isRgb(pixelOf(image, 5, 5), 255, 128, 128, halfTolerance));
    check(isRgb(pixelOf(image, 15, 5), 191, 128, 191, quarterTolerance));
    check(isRgb(pixelOf(image, 25, 5), 191, 191, 255, quarterTolerance));
    check(isRgb(pixelOf(image, 15, 15), 128, 255, 128, halfTolerance));
    check(isRgb(pixelOf(image, 15, 25), 0, 255, 0));
};

auto tLayerState = test("CanvasTransparencyLayer/theStateCarriesInAndComesBack") = []
{
    if (!hasDevice())
        return;

    auto draw = [](UI::Graphics& g)
    {
        const auto allGreen =
            Gradient::linear({0.f, 0.f}, green, {40.f, 0.f}, green);

        g.setColour(red);
        g.setFontSize(21.f);
        g.translate(2.f, 1.f);
        g.setGradient(allGreen);
        g.reduceClipRegion({0.f, 0.f, 30.f, 25.f});

        g.beginTransparencyLayer();
        check(hasColour(g, red));
        check(g.getFont().pointSize == 21.f);
        check(g.hasGradient());
        check(isNear(g.getClipBounds().w, 30.f));
        g.fillRect({0.f, 0.f, 5.f, 5.f});

        g.clearGradient();
        g.fillRect({5.f, 0.f, 5.f, 5.f});
        g.setColour(blue);
        g.setFontSize(9.f);
        g.translate(10.f, 0.f);
        g.reduceClipRegion({0.f, 0.f, 5.f, 5.f});
        g.fillAll();
        g.endTransparencyLayer();

        check(hasColour(g, red));
        check(g.getFont().pointSize == 21.f);
        check(g.hasGradient());
        check(isNear(g.getClipBounds().x, 0.f));
        check(isNear(g.getClipBounds().w, 30.f));
        g.fillRect({0.f, 10.f, 50.f, 5.f});
        g.clearGradient();
        g.fillRect({0.f, 15.f, 5.f, 5.f});
    };

    auto image = Fixture {draw}.render();
    check(isRgb(pixelOf(image, 3, 3), 0, 255, 0, 1), "the gradient carries in");
    check(isRgb(pixelOf(image, 9, 3), 255, 0, 0));
    check(isRgb(pixelOf(image, 14, 3), 0, 0, 255));
    check(isRgb(pixelOf(image, 18, 3), 255, 255, 255));
    check(isRgb(pixelOf(image, 20, 12), 0, 255, 0, 1), "the gradient is back");
    check(isRgb(pixelOf(image, 33, 12), 255, 255, 255), "the clip is back");
    check(isRgb(pixelOf(image, 3, 18), 255, 0, 0));
};

auto tContents = test("CanvasTransparencyLayer/everyKindOfDrawingFadesAsOne") = []
{
    if (!hasDevice())
        return;

    auto shapes = Fixture {[](UI::Graphics& g)
                           {
                               fillBox(g, {2.f, 3.f, 20.f, 15.f}, red);
                               g.setColour({0.f, 0.f, 1.f, 0.6f});
                               g.fillRoundedRect({8.f, 6.f, 25.f, 20.f}, 7.f);
                               g.drawLine({1.f, 28.f}, {38.f, 2.f}, 1.5f);
                           }};
    checkGroupsAsOneImage("shapes", shapes);

    auto text = Fixture {[](UI::Graphics& g)
                         {
                             fillBox(g, {0.f, 0.f, 20.f, 30.f}, cyan);
                             g.setColour(Color::black());
                             g.setFontSize(16.f);
                             g.drawText("Ag\xF0\x9F\x98\x80", Point {2.f, 20.f});
                         }};
    checkGroupsAsOneImage("text", text);

    auto picture = eacp::Graphics::Image {8, 8};

    for (auto y = 0; y < 8; ++y)
        for (auto x = 0; x < 8; ++x)
            picture.set(x, y, {(float) x / 7.f, (float) y / 7.f, 0.5f, 1.f});

    auto cache = ImageCache {};
    auto image = cache.get(picture);
    auto images = Fixture {[&](UI::Graphics& g)
                           {
                               g.fillAll(yellow);
                               g.drawImage(image, {4.f, 5.f, 24.f, 16.f});
                           }};
    checkGroupsAsOneImage("an image", images);

    auto layers = Fixture {[](UI::Graphics&) {}};
    auto layer = Layer {layers.content};
    layer.setBounds({5.f, 5.f, 20.f, 15.f});
    layer.onPaint = [](UI::Graphics& g) { g.fillAll(blue); };
    layers.content.draw = [&](UI::Graphics& g)
    {
        fillBox(g, {0.f, 0.f, 15.f, 30.f}, red);
        g.drawLayer(layer);
    };
    checkGroupsAsOneImage("a layer", layers);
};

auto tEmpty = test("CanvasTransparencyLayer/emptyOrNonFiniteLayersDrawNothing") = []
{
    if (!hasDevice())
        return;

    struct Case
    {
        std::string_view name;
        Rect bounds;
        float opacity = 1.f;
    };

    const auto box = Rect {5.f, 5.f, 10.f, 10.f};

    for (const auto& [name, bounds, opacity]:
         Vector<Case> {{"no size", {}},
                       {"no size within a pixel", {5.5f, 5.5f, 0.f, 0.f}},
                       {"no width", {5.5f, 5.f, 0.f, 10.f}},
                       {"a negative size", {15.f, 15.f, -10.f, -10.f}},
                       {"a NaN place", {notANumber, 5.f, 10.f, 10.f}},
                       {"a NaN size", {5.f, 5.f, 10.f, notANumber}},
                       {"an infinite size", {0.f, 0.f, infinity, infinity}},
                       {"an infinite place", {-infinity, 5.f, 10.f, 10.f}},
                       {"a NaN opacity", box, notANumber},
                       {"an infinite opacity", box, infinity}})
    {
        for (auto mode: {UI::BlendMode::normal, UI::BlendMode::copy})
        {
            auto draw = [&](UI::Graphics& g)
            {
                fillBox(g, {0.f, 0.f, 40.f, 20.f}, red);
                g.setBlendMode(mode);
                g.beginTransparencyLayer(bounds, opacity);
                fillBox(g, {0.f, 0.f, 40.f, 30.f}, blue);
                g.endTransparencyLayer();
                fillBox(g, {0.f, 20.f, 40.f, 10.f}, green);
            };

            auto image = Fixture {draw}.render();
            auto reds = Testing::countPixels(image, Testing::isRed);
            auto greens = Testing::countPixels(image, Testing::isGreen);
            check(reds == 800 && greens == 400, name);
        }
    }

    auto pixelAt = [](float opacity)
    {
        auto draw = [&](UI::Graphics& g)
        {
            auto group = TransparencyLayer {g, opacity};
            g.fillAll(red);
        };
        return pixelOf(Fixture {draw}.render(), 5, 5);
    };

    check(isRgb(pixelAt(-3.f), 255, 255, 255));
    check(isRgb(pixelAt(0.f), 255, 255, 255));
    check(isRgb(pixelAt(7.f), 255, 0, 0));
    check(isRgb(pixelAt(notANumber), 255, 255, 255));
};

auto tUnbalanced = test("CanvasTransparencyLayer/unbalancedCallsKeepTheState") = []
{
    if (!hasDevice())
        return;

    auto endAlone = [](UI::Graphics& g)
    {
        g.setColour(red);
        g.endTransparencyLayer();
        g.saveState();
        g.setColour(blue);
        g.translate(10.f, 0.f);
        g.endTransparencyLayer();
        check(hasColour(g, blue));
        g.fillRect({0.f, 0.f, 10.f, 10.f});
        g.restoreState();
        g.fillRect({0.f, 0.f, 10.f, 10.f});
    };

    auto image = Fixture {endAlone}.render();
    check(isRgb(pixelOf(image, 5, 5), 255, 0, 0));
    check(isRgb(pixelOf(image, 15, 5), 0, 0, 255));

    auto restoredInside = [](UI::Graphics& g)
    {
        g.setColour(red);
        g.saveState();
        g.setColour(blue);
        g.reduceClipRegion({0.f, 0.f, 20.f, 30.f});
        g.beginTransparencyLayer(0.5f);
        g.setColour(green);

        for (auto i = 0; i < 3; ++i)
            g.restoreState();

        check(hasColour(g, green));
        g.fillRect({0.f, 0.f, 40.f, 10.f});
        g.endTransparencyLayer();

        check(hasColour(g, blue));
        g.fillRect({0.f, 10.f, 40.f, 10.f});
        g.restoreState();

        check(hasColour(g, red));
        g.fillRect({0.f, 20.f, 40.f, 10.f});
    };

    image = Fixture {restoredInside}.render();
    check(isRgb(pixelOf(image, 5, 5), 128, 255, 128, halfTolerance));
    check(isRgb(pixelOf(image, 25, 5), 255, 255, 255));
    check(isRgb(pixelOf(image, 5, 15), 0, 0, 255));
    check(isRgb(pixelOf(image, 25, 15), 255, 255, 255));
    check(isRgb(pixelOf(image, 25, 25), 255, 0, 0));

    auto savedInside = [](UI::Graphics& g)
    {
        g.setColour(red);
        g.saveState();
        g.setColour(blue);
        g.beginTransparencyLayer(0.5f);
        g.fillRect({0.f, 0.f, 40.f, 10.f});
        g.saveState();
        g.translate(7.f, 7.f);
        g.setBlendMode(UI::BlendMode::clear);
        g.saveState();
        g.reduceClipRegion({0.f, 0.f, 1.f, 1.f});
        g.endTransparencyLayer();

        check(hasColour(g, blue));
        g.fillRect({0.f, 10.f, 40.f, 10.f});
        g.restoreState();
        check(hasColour(g, red));
        g.fillRect({0.f, 20.f, 40.f, 10.f});
        g.restoreState();
        check(hasColour(g, red));
    };

    image = Fixture {savedInside}.render();
    check(isRgb(pixelOf(image, 35, 5), 128, 128, 255, halfTolerance));
    check(isRgb(pixelOf(image, 35, 15), 0, 0, 255));
    check(isRgb(pixelOf(image, 35, 25), 255, 0, 0));
};

auto tLeftOpen = test("CanvasTransparencyLayer/oneLeftOpenEndsWithThePaint") = []
{
    if (!hasDevice())
        return;

    auto leftOpen = [](UI::Graphics& g)
    {
        g.saveState();
        g.beginTransparencyLayer(0.5f);
        fillBox(g, {0.f, 0.f, 20.f, 30.f}, red);
        g.saveState();
        g.reduceClipRegion({20.f, 0.f, 10.f, 30.f});
        g.beginTransparencyLayer(0.5f);
        g.saveState();
        g.setBlendMode(UI::BlendMode::multiply);
        g.fillAll(blue);
    };

    auto fixture = Fixture {leftOpen};
    auto first = fixture.render();
    check(isRgb(pixelOf(first, 5, 5), 255, 128, 128, halfTolerance));
    check(isRgb(pixelOf(first, 25, 5), 191, 191, 255, quarterTolerance));
    check(isRgb(pixelOf(first, 35, 5), 255, 255, 255));

    fixture.content.repaint();
    auto second = fixture.render();
    check(fixture.content.paints == 2);
    check(Testing::largestDifference(first, second) == 0);

    fixture.content.draw = [](UI::Graphics& g) { g.fillAll(green); };
    fixture.content.repaint();
    auto third = fixture.render();
    check(isRgb(pixelOf(third, 0, 0), 0, 255, 0));
    check(isRgb(pixelOf(third, 39, 29), 0, 255, 0));

    auto tooLarge = Fixture {leftOpen};
    tooLarge.content.setBounds({0.f, 0.f, 5000.f, 10.f});
    check(inkedPixels(tooLarge.render()) == 0, "with no canvas to draw on");
};

auto tRepeatedPaint = test("CanvasTransparencyLayer/paintsInARowMatch") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {[](UI::Graphics& g)
                            {
                                g.fillAll(yellow);
                                g.setBlendMode(UI::BlendMode::multiply);
                                auto group = TransparencyLayer {g, 0.3f};
                                g.setColour(cyan);
                                g.fillRoundedRect({3.f, 3.f, 30.f, 20.f}, 8.f);
                                auto inner = TransparencyLayer {g, 0.7f};
                                g.setColour(red);
                                g.drawText("Layer", Point {4.f, 18.f});
                            }};

    auto first = fixture.render();
    fixture.content.repaint();
    auto second = fixture.render();
    check(fixture.content.paints == 2);
    check(Testing::largestDifference(first, second) == 0);
};

auto tOrdinary =
    test("CanvasTransparencyLayer/anOrdinaryComponentDrawsDirectly") = []
{
    if (!hasDevice())
        return;

    auto log = Testing::LogCapture {};
    auto reports = [&]
    { return log.count("Graphics::beginTransparencyLayer is only"); };

    auto draw = [](UI::Graphics& g)
    {
        g.setColour(red);
        g.endTransparencyLayer();
        g.saveState();

        {
            auto group = TransparencyLayer {g, {0.f, 0.f, 20.f, 10.f}, 0.5f};
            g.restoreState();
            g.restoreState();
            check(hasColour(g, red));
            g.fillAll();
            g.saveState();
            g.setColour(blue);
            g.translate(10.f, 0.f);
            g.fillRect({0.f, 0.f, 30.f, 30.f});
        }

        check(hasColour(g, red));
        g.fillRect({0.f, 20.f, 40.f, 10.f});

        {
            auto nothing = TransparencyLayer {g, {5.5f, 12.f, 0.f, 5.f}};
            g.fillAll(green);
        }

        g.beginTransparencyLayer();
        g.saveState();
    };

    auto image = Fixture {draw, false}.render();
    check(isRgb(pixelOf(image, 5, 5), 255, 0, 0));
    check(isRgb(pixelOf(image, 15, 5), 0, 0, 255));
    check(isRgb(pixelOf(image, 25, 5), 255, 255, 255));
    check(isRgb(pixelOf(image, 15, 15), 255, 255, 255));
    check(isRgb(pixelOf(image, 35, 25), 255, 0, 0));
    check(Testing::countPixels(image, Testing::isGreen) == 0);
    check(reports() == 1);

    auto recorder = Recorder {};
    recorder.g.fillRect({0.f, 0.f, 5.f, 5.f});
    recorder.g.beginTransparencyLayer(0.5f);
    recorder.g.fillRect({0.f, 0.f, 5.f, 5.f});
    recorder.g.endTransparencyLayer();
    recorder.g.fillRect({0.f, 0.f, 5.f, 5.f});
    check(recorder.list.getClips().empty(), "no clip to break the batch");
};
} // namespace CanvasTransparencyLayerTests
