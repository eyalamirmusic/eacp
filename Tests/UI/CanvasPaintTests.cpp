#include "Common.h"

#include <eacp/Canvas/ColorCanvas.h>
#include <eacp/TestSupport/LogCapture.h>
#include <eacp/TestSupport/Pixels.h>

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <string>

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace CanvasPaintTests
{
namespace
{
using Draw = std::function<void(UI::Graphics&)>;

constexpr auto side = 80.f;

// In 8-bit steps: the canvas and its texture hold rounded premultiplied bytes, and
// the host rounds again blending them, where the normal renderer blends each fill
// straight onto the frame.
constexpr auto routeTolerance = 1;

// For translucent fills over each other. The canvas rounds as CoreGraphics does,
// the source and then the sum, which here ends up to 1.4 from the exact colour; a
// device that rounds the normal renderer's halves the other way makes that 2.
constexpr auto overlappingTranslucentTolerance = 2;

struct Painted final : Component
{
    explicit Painted(const Draw& drawToUse = [](UI::Graphics&) {})
        : draw(drawToUse)
    {
    }

    void paint(UI::Graphics& g) override
    {
        ++paints;
        draw(g);
    }

    void paintOverChildren(UI::Graphics& g) override { drawOver(g); }

    Draw draw;
    Draw drawOver = [](UI::Graphics&) {};
    int paints = 0;
};

struct CanvasHost final : HostFor<Component>
{
    CanvasHost()
        : HostFor(HostOptions {.background = Color::white()})
    {
        setBounds({0.f, 0.f, side, side});
        resized();
        setAnimationClockEnabled(false);
    }

    using ComponentHost::deviceRestored;
};

// One component of a host, painted on a canvas.
struct Fixture
{
    explicit Fixture(const Draw& draw, bool onCanvas = true)
        : content(draw)
    {
        content.setPaintedOnCanvas(onCanvas);
        host.root.addAndMakeVisible(content);
        content.setBounds({10.f, 20.f, 40.f, 30.f});
    }

    eacp::Graphics::Image render(float scale = 1.f)
    {
        return host.renderToImage(scale);
    }

    CanvasHost host;
    Painted content;
};

Draw fillWith(const Color& colour)
{
    return [colour](UI::Graphics& g) { g.fillAll(colour); };
}

bool shows(const eacp::Graphics::Image& image, int x, int y, const Color& colour)
{
    return Testing::isNearColor(image.at(x, y), colour);
}

int routeDifference(const Draw& draw, float scale, const Rect& bounds)
{
    auto recorded = Fixture {draw, false};
    auto onCanvas = Fixture {draw};

    recorded.content.setBounds(bounds);
    onCanvas.content.setBounds(bounds);

    auto expected = recorded.render(scale);
    auto actual = onCanvas.render(scale);

    check(Testing::countPixels(expected,
                               [](const Color& c)
                               { return !Testing::isNearColor(c, Color::white()); })
              > 0,
          "the scene draws something");

    return Testing::largestDifference(expected, actual);
}

void checkSameByBothRoutes(const Draw& draw, int tolerance = routeTolerance)
{
    for (auto scale: {1.f, 2.f})
    {
        auto difference = routeDifference(draw, scale, {10.f, 20.f, 40.f, 30.f});
        check(difference <= tolerance,
              Strings::concat("at scale ",
                              std::to_string((int) scale),
                              ": differs by ",
                              std::to_string(difference)));
    }
}
} // namespace

auto tOpaque = test("CanvasPaint/opaqueRectsMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    checkSameByBothRoutes(
        [](UI::Graphics& g)
        {
            g.setColour({0.9f, 0.5f, 0.1f});
            g.fillRect({2.f, 3.f, 20.f, 10.f});
            g.setColour({0.2f, 0.4f, 0.8f});
            g.fillRect({15.f, 8.f, 20.f, 15.f});
        });
};

auto tTranslucent = test("CanvasPaint/translucentRectsMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    checkSameByBothRoutes(
        [](UI::Graphics& g)
        {
            g.fillAll({0.1f, 0.7f, 0.3f, 0.25f});
            g.setColour({0.9f, 0.2f, 0.1f, 0.5f});
            g.fillRect({2.f, 3.f, 20.f, 10.f});
            g.setColour({0.2f, 0.4f, 0.8f, 0.7f});
            g.fillRect({15.f, 8.f, 20.f, 15.f});
        },
        overlappingTranslucentTolerance);
};

auto tState = test("CanvasPaint/translateAndStateMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    checkSameByBothRoutes(
        [](UI::Graphics& g)
        {
            g.setColour(red);
            g.translate(4.f, 5.f);

            {
                auto scope = UI::Graphics::ScopedState {g};
                g.setColour(blue);
                g.translate(10.f, 3.f);
                g.fillRect({0.f, 0.f, 6.f, 7.f});
                check(g.getColour().b == 1.f);
                check(g.getClipBounds().x == -14.f);
            }

            check(g.getColour().r == 1.f);
            g.fillRect({0.f, 0.f, 6.f, 7.f});
        });
};

auto tOutside = test("CanvasPaint/paintingPastTheBoundsIsCut") = []
{
    if (!hasDevice())
        return;

    checkSameByBothRoutes(
        [](UI::Graphics& g)
        {
            g.setColour(green);
            g.fillRect({-10.f, 20.f, 100.f, 100.f});
        });

    auto fixture = Fixture {[](UI::Graphics& g)
                            {
                                g.setColour(green);
                                g.fillRect({-10.f, -10.f, 100.f, 100.f});
                            }};
    fixture.content.setPaintingIsUnclipped(true);
    auto image = fixture.render();

    check(shows(image, 11, 21, green));
    check(shows(image, 5, 25, Color::white()), "cut even when unclipped");
    check(shows(image, 55, 25, Color::white()));
};

auto tFraction = test("CanvasPaint/aFractionalPositionMatchesTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto draw = [](UI::Graphics& g)
    {
        g.setColour(red);
        g.fillRect({4.f, 4.f, 20.f, 10.f});
    };

    check(routeDifference(draw, 1.f, {10.5f, 20.f, 40.f, 30.f}) <= routeTolerance);
};

auto tOrder = test("CanvasPaint/childrenAndPaintOverChildrenKeepTheirOrder") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {fillWith(red)};
    auto child = Painted {fillWith(green)};
    fixture.content.addAndMakeVisible(child);
    child.setBounds({10.f, 10.f, 20.f, 40.f});
    fixture.content.drawOver = [](UI::Graphics& g)
    {
        g.setColour(blue);
        g.fillRect({15.f, 15.f, 5.f, 5.f});
    };

    auto checkOrder = [&]
    {
        auto image = fixture.render();
        check(shows(image, 12, 22, red));
        check(shows(image, 22, 32, green), "a child is over its parent");
        check(shows(image, 27, 37, blue), "paintOverChildren is over the child");
        check(shows(image, 25, 55, Color::white()), "a child is cut to its parent");
    };

    checkOrder();
    child.setPaintedOnCanvas(true);
    checkOrder();
};

auto tClip = test("CanvasPaint/aParentCutsItsCanvasChild") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {fillWith(red), false};
    auto child = Painted {fillWith(green)};
    child.setPaintedOnCanvas(true);
    fixture.content.addAndMakeVisible(child);
    child.setBounds({30.f, 20.f, 40.f, 30.f});

    auto image = fixture.render();
    check(shows(image, 45, 45, green));
    check(shows(image, 55, 45, Color::white()));
    check(shows(image, 45, 55, Color::white()));
};

auto tFaded = test("CanvasPaint/aFadedGroupFadesItsCanvas") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {fillWith(red)};
    auto group = Layer {fixture.host.root};
    group.setBounds({0.f, 0.f, side, side});
    group.setContent(&fixture.content);
    group.setOpacity(0.5f);

    auto cover = Painted {[&](UI::Graphics& g) { g.drawLayer(group); }};
    fixture.host.root.addAndMakeVisible(cover);
    cover.setBounds({0.f, 0.f, side, side});

    check(shows(fixture.render(), 20, 30, {1.f, 0.5f, 0.5f}));

    fixture.content.draw = fillWith(blue);
    fixture.content.repaint();
    check(shows(fixture.render(), 20, 30, {0.5f, 0.5f, 1.f}),
          "the group shows the repaint");
};

auto tRepaint = test("CanvasPaint/onlyARepaintDrawsTheCanvasAgain") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {fillWith(red)};
    check(shows(fixture.render(), 20, 30, red));
    auto settled = fixture.content.paints;
    check(settled == 1);
    check(fixture.host.getLastRenderedLayerCount() == 1);

    fixture.content.draw = [](UI::Graphics& g)
    {
        g.setColour(blue);
        g.fillRect({0.f, 0.f, 20.f, 30.f});
    };
    check(shows(fixture.render(), 20, 30, red), "nothing asked for a repaint");
    check(fixture.content.paints == settled);
    check(fixture.host.getLastRenderedLayerCount() == 0);

    fixture.content.repaint();
    auto image = fixture.render();
    check(fixture.content.paints == settled + 1);
    check(shows(image, 20, 30, blue));
    check(shows(image, 40, 30, Color::white()), "the old paint is cleared");
};

auto tMove = test("CanvasPaint/aWholePixelMoveKeepsTheCanvas") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {fillWith(red)};
    fixture.render();

    fixture.content.setBounds({15.f, 25.f, 40.f, 30.f});
    auto image = fixture.render();
    check(shows(image, 12, 22, Color::white()));
    check(shows(image, 53, 53, red));
    check(fixture.content.paints == 1);

    fixture.content.setBounds({15.5f, 25.f, 40.f, 30.f});
    fixture.render();
    check(fixture.content.paints == 2, "a new place within the pixel paints again");
    fixture.render();
    check(fixture.content.paints == 2);
};

auto tResize = test("CanvasPaint/aResizeOrScaleChangeDrawsTheCanvasAgain") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {fillWith(red)};
    fixture.render();

    fixture.content.setBounds({10.f, 20.f, 60.f, 50.f});
    check(shows(fixture.render(), 68, 68, red));
    check(fixture.content.paints == 2);

    fixture.content.setBounds({10.f, 20.f, 20.f, 10.f});
    auto smaller = fixture.render();
    check(shows(smaller, 28, 28, red));
    check(shows(smaller, 32, 28, Color::white()));
    check(shows(smaller, 28, 32, Color::white()));

    auto scaled = fixture.render(2.f);
    check(fixture.content.paints == 4);
    check(shows(scaled, 58, 58, red));
    check(shows(scaled, 62, 58, Color::white()));

    fixture.content.setBounds({10.f, 20.f, 0.f, 10.f});
    check(shows(fixture.render(), 11, 25, Color::white()), "an empty one is fine");
    fixture.content.setBounds({10.f, 20.f, 20.f, 10.f});
    check(shows(fixture.render(), 11, 25, red), "and comes back");
};

auto tOptInAndOut = test("CanvasPaint/aComponentSwitchesRouteAndBack") = []
{
    if (!hasDevice())
        return;

    auto plain = Component {};
    check(!plain.isPaintedOnCanvas(), "off by default");
    check(plain.getLayers().empty());

    auto fixture = Fixture {fillWith(red), false};
    fixture.render();
    check(fixture.host.getLastRenderedLayerCount() == 0);

    for (auto onCanvas: {true, false, true})
    {
        fixture.content.setPaintedOnCanvas(onCanvas);
        check(fixture.content.isPaintedOnCanvas() == onCanvas);
        check(shows(fixture.render(), 20, 30, red));
        check(fixture.host.getLastRenderedLayerCount() == (onCanvas ? 1 : 0));
    }
};

auto tHidden = test("CanvasPaint/aHiddenComponentPaintsOnceShown") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {fillWith(red)};
    fixture.content.setVisible(false);
    check(shows(fixture.render(), 20, 30, Color::white()));
    check(fixture.content.paints == 0);

    fixture.content.setVisible(true);
    check(shows(fixture.render(), 20, 30, red));
};

auto tRepaintInside = test("CanvasPaint/aRepaintInsidePaintLandsNextFrame") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {[](UI::Graphics&) {}};
    fixture.content.draw = [&](UI::Graphics& g)
    {
        auto isFirst = fixture.content.paints == 1;
        g.fillAll(isFirst ? red : blue);

        if (isFirst)
            fixture.content.repaint();
    };

    check(shows(fixture.render(), 20, 30, red));
    check(shows(fixture.render(), 20, 30, blue));
    check(fixture.content.paints == 2);
};

auto tWarmUp = test("CanvasPaint/paintedAheadOfTheFrameIsShownInIt") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {fillWith(red)};
    fixture.render();

    fixture.content.draw = fillWith(blue);
    fixture.content.repaint();
    fixture.host.paintDirtyComponents();

    check(shows(fixture.render(), 20, 30, blue));
    check(fixture.content.paints == 2);
};

auto tDevice = test("CanvasPaint/aRestoredDeviceDrawsTheCanvasAgain") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {fillWith(red)};
    fixture.render();

    fixture.host.deviceRestored();
    check(shows(fixture.render(), 20, 30, red));
    check(fixture.content.paints == 2);
};

auto tUnsupported = test("CanvasPaint/unsupportedCallsAreNamedAndDrawNothing") = []
{
    if (!hasDevice())
        return;

    auto log = Testing::LogCapture {};
    auto fixture = Fixture {[](UI::Graphics&) {}};
    auto layer = Layer {fixture.content};
    auto everywhere = Rect {0.f, 0.f, 40.f, 30.f};
    auto measured = 0.f;
    auto advance = 0.f;

    auto picture = fixture.host.getImageCache().get(fixture.render());
    fixture.content.repaint();

    fixture.content.draw = [&](UI::Graphics& g)
    {
        g.setColour(red);
        g.drawShadow({everywhere, 4.f});
        g.drawLayer(layer);
        g.drawImage(picture, everywhere);
        measured = g.measureText("Canvas");
        advance = g.drawText("Canvas", {2.f, 20.f});
    };

    auto image = fixture.render();
    fixture.content.repaint();
    fixture.render();

    auto isInked = [](const Color& c)
    { return !Testing::isNearColor(c, Color::white()); };
    check(Testing::countPixels(image, isInked) == 0);
    check(measured > 0.f);
    check(advance == measured);

    for (auto* call: {"drawShadow", "drawLayer", "drawImage", "drawText"})
        check(log.count(Strings::concat("Graphics::", call, " is not supported"))
                  == 1,
              call);
};

namespace
{
// In 8-bit steps. An edge pixel is one the normal renderer shows unlike a
// neighbour.
struct ShapeDifference
{
    int atEdges = 0;
    int elsewhere = 0;
};

bool isAtEdge(const eacp::Graphics::Image& image, int x, int y)
{
    auto centre = image.at(x, y);

    for (auto j = std::max(0, y - 1); j <= std::min(image.height() - 1, y + 1); ++j)
        for (auto i = std::max(0, x - 1); i <= std::min(image.width() - 1, x + 1);
             ++i)
            if (!Testing::isNearColor(image.at(i, j), centre, 1.5f / 255.f))
                return true;

    return false;
}

// What a component draws, made for it once so that it may hold PathShapes.
using Scene = std::function<Draw(Component&)>;

Scene sceneOf(const Draw& draw)
{
    return [draw](Component&) { return draw; };
}

ShapeDifference shapeDifference(const Scene& scene, float scale, const Rect& bounds)
{
    auto recorded = Fixture {[](UI::Graphics&) {}, false};
    auto onCanvas = Fixture {[](UI::Graphics&) {}};

    recorded.content.draw = scene(recorded.content);
    onCanvas.content.draw = scene(onCanvas.content);

    recorded.content.setBounds(bounds);
    onCanvas.content.setBounds(bounds);

    auto expected = recorded.render(scale);
    auto actual = onCanvas.render(scale);
    auto difference = ShapeDifference {};
    auto inked = 0;

    for (auto y = 0; y < expected.height(); ++y)
    {
        for (auto x = 0; x < expected.width(); ++x)
        {
            auto p = expected.at(x, y);
            auto q = actual.at(x, y);
            auto largest = std::max(
                {std::abs(p.r - q.r), std::abs(p.g - q.g), std::abs(p.b - q.b)});
            auto steps = (int) std::lround(largest * 255.f);

            auto& kind =
                isAtEdge(expected, x, y) ? difference.atEdges : difference.elsewhere;
            kind = std::max(kind, steps);
            inked += Testing::isNearColor(p, Color::white()) ? 0 : 1;
        }
    }

    check(inked > 0, "the scene draws something");
    return difference;
}

void checkScene(std::string_view name,
                const Scene& scene,
                int edgeTolerance,
                const Rect& bounds = {10.f, 20.f, 40.f, 30.f},
                int tolerance = routeTolerance)
{
    for (auto scale: {1.f, 2.f})
    {
        auto difference = shapeDifference(scene, scale, bounds);
        auto measured = Strings::concat(name,
                                        " at scale ",
                                        std::to_string((int) scale),
                                        ": edges differ by ",
                                        std::to_string(difference.atEdges),
                                        ", the rest by ",
                                        std::to_string(difference.elsewhere));
        check(difference.elsewhere <= tolerance, measured);
        check(difference.atEdges <= edgeTolerance, measured);
    }
}

void checkShape(std::string_view name,
                const Draw& draw,
                int edgeTolerance,
                const Rect& bounds = {10.f, 20.f, 40.f, 30.f})
{
    checkScene(name, sceneOf(draw), edgeTolerance, bounds);
}

Draw inBlack(const Draw& draw)
{
    return [draw](UI::Graphics& g)
    {
        g.setColour(Color::black());
        draw(g);
    };
}

const auto shapeBox = Rect {3.f, 3.f, 34.f, 24.f};

// Largest edge difference allowed by kind of edge: the canvas takes the exact area
// covered, the normal renderer a distance from the pixel's centre.
constexpr auto exactEdges = routeTolerance;
constexpr auto curvedEdges = 26;
constexpr auto taperingEdges = 40;
constexpr auto thinCapEdges = 40;
constexpr auto fractionalCornerEdges = 64;
constexpr auto underAPixelEdges = 75;

// `radii` must fit the box.
bool isInside(Point point, const Rect& box, const CornerRadii& radii)
{
    auto isCutBy = [&](float radius, Point corner)
    {
        auto x = radius - std::abs(point.x - corner.x);
        auto y = radius - std::abs(point.y - corner.y);
        return x > 0.f && y > 0.f && std::hypot(x, y) > radius;
    };

    auto isInBox = point.x > box.x && point.x < box.right() && point.y > box.y
                   && point.y < box.bottom();

    return isInBox && !isCutBy(radii.topLeft, {box.x, box.y})
           && !isCutBy(radii.topRight, {box.right(), box.y})
           && !isCutBy(radii.bottomRight, {box.right(), box.bottom()})
           && !isCutBy(radii.bottomLeft, {box.x, box.bottom()});
}

// In 8-bit steps, against the share of points of each pixel that are inside.
int sceneDifferenceFromSampled(const Scene& scene,
                               const std::function<bool(Point)>& isCovered)
{
    constexpr auto samples = 32;

    auto fixture = Fixture {[](UI::Graphics&) {}};
    fixture.content.draw = scene(fixture.content);
    auto image = fixture.render();
    auto largest = 0.f;

    for (auto y = 0; y < 30; ++y)
    {
        for (auto x = 0; x < 40; ++x)
        {
            auto covered = 0;

            for (auto j = 0; j < samples; ++j)
                for (auto i = 0; i < samples; ++i)
                    covered += isCovered({(float) x + ((float) i + 0.5f) / samples,
                                          (float) y + ((float) j + 0.5f) / samples})
                                   ? 1
                                   : 0;

            auto expected = 1.f - (float) covered / (samples * samples);
            largest =
                std::max(largest, std::abs(image.at(x + 10, y + 20).r - expected));
        }
    }

    return (int) std::lround(largest * 255.f);
}

int differenceFromSampled(const Draw& draw,
                          const std::function<bool(Point)>& isCovered)
{
    return sceneDifferenceFromSampled(sceneOf(inBlack(draw)), isCovered);
}
} // namespace

// The normal renderer cuts a corner off where it crosses the middle of the box.
auto tLargeCorner = test("CanvasPaint/aCornerPastTheMiddleIsDrawnWhole") = []
{
    if (!hasDevice())
        return;

    constexpr auto sampledTolerance = 6;

    auto radii = CornerRadii {20.f, 0.f, 4.f, 0.f};
    auto isInBox = [=](Point point) { return isInside(point, shapeBox, radii); };
    auto isInBorder = [=](Point point)
    {
        return isInBox(point)
               && !isInside(point, {4.f, 4.f, 32.f, 22.f}, {19.f, 0.f, 3.f, 0.f});
    };

    auto filled = differenceFromSampled(
        [=](UI::Graphics& g) { g.fillRoundedRect(shapeBox, radii); }, isInBox);
    auto bordered = differenceFromSampled(
        [=](UI::Graphics& g) { g.drawRoundedRect(shapeBox, radii, 1.f); },
        isInBorder);
    auto clipped = differenceFromSampled(
        [=](UI::Graphics& g)
        {
            g.reduceClipRegion(shapeBox, radii);
            g.fillAll();
        },
        isInBox);

    check(filled <= sampledTolerance);
    check(bordered <= sampledTolerance);
    check(clipped <= sampledTolerance);
};

auto tRounded = test("CanvasPaint/roundedRectsMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto rounded = [](const Rect& box, const CornerRadii& radii)
    { return inBlack([=](UI::Graphics& g) { g.fillRoundedRect(box, radii); }); };

    checkShape("uniform", rounded(shapeBox, CornerRadii::all(6.f)), curvedEdges);
    checkShape("corners", rounded(shapeBox, {0.f, 4.f, 8.f, 12.f}), curvedEdges);
    checkShape("oversized", rounded(shapeBox, CornerRadii::all(50.f)), curvedEdges);
    checkShape("circle",
               rounded({5.f, 5.f, 20.f, 20.f}, CornerRadii::all(10.f)),
               curvedEdges);
    checkShape("fractional",
               rounded({3.3f, 3.6f, 33.1f, 22.7f}, CornerRadii::all(6.f)),
               curvedEdges);
    checkShape(
        "negative radii", rounded(shapeBox, CornerRadii::all(-4.f)), exactEdges);
    checkShape("one radius",
               inBlack([](UI::Graphics& g) { g.fillRoundedRect(shapeBox, 5.f); }),
               curvedEdges);
    checkShape(
        "translucent",
        [](UI::Graphics& g)
        {
            g.setColour({0.9f, 0.2f, 0.1f, 0.5f});
            g.fillRoundedRect({2.f, 3.f, 24.f, 18.f}, 6.f);
            g.setColour({0.2f, 0.4f, 0.8f, 0.7f});
            g.fillRoundedRect({12.f, 9.f, 24.f, 18.f}, {8.f, 2.f, 5.f, 0.f});
        },
        curvedEdges);
};

auto tBorders = test("CanvasPaint/bordersMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto border = [](const CornerRadii& radii, const BorderWidths& widths)
    {
        return inBlack([=](UI::Graphics& g)
                       { g.drawRoundedRect(shapeBox, radii, widths); });
    };
    auto six = CornerRadii::all(6.f);

    checkShape("square",
               inBlack([](UI::Graphics& g) { g.drawRect(shapeBox, 3.f); }),
               exactEdges);
    checkShape("hairline",
               inBlack([](UI::Graphics& g) { g.drawRect(shapeBox); }),
               exactEdges);
    checkShape(
        "square, differing widths",
        inBlack([](UI::Graphics& g) { g.drawRect(shapeBox, {1.f, 2.f, 5.f, 0.f}); }),
        exactEdges);
    checkShape("rounded", border(six, BorderWidths::all(2.f)), curvedEdges);
    checkShape("rounded hairline", border(six, BorderWidths::all(1.f)), curvedEdges);
    checkShape("differing widths", border(six, {1.f, 2.f, 4.f, 3.f}), curvedEdges);
    checkShape("differing corners",
               border({0.f, 4.f, 8.f, 11.f}, BorderWidths::all(3.f)),
               curvedEdges);
    checkShape(
        "swallowed corners", border(six, BorderWidths::all(8.f)), curvedEdges);
    checkShape("corners swallowed by one side",
               border(six, {8.f, 2.f, 1.f, 2.f}),
               curvedEdges);
    checkShape("missing sides", border(six, {0.f, 3.f, 0.f, 3.f}), taperingEdges);
    checkShape("a negative side", border(six, {-5.f, 3.f, 2.f, 3.f}), taperingEdges);
    checkShape("filling the box", border(six, BorderWidths::all(12.f)), curvedEdges);
    checkShape(
        "filling it by one side", border(six, {40.f, 1.f, 1.f, 1.f}), curvedEdges);
    checkShape("a pill with a thick side",
               border(CornerRadii::all(12.f), {2.f, 2.f, 14.f, 2.f}),
               curvedEdges);
    checkShape(
        "translucent",
        [](UI::Graphics& g)
        {
            g.setColour({0.2f, 0.4f, 0.8f, 0.5f});
            g.drawRoundedRect(shapeBox, 6.f, 3.f);
        },
        curvedEdges);
};

auto tLines = test("CanvasPaint/linesMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto line = [](Point a, Point b, float thickness)
    { return inBlack([=](UI::Graphics& g) { g.drawLine(a, b, thickness); }); };

    checkShape("horizontal", line({4.f, 10.f}, {34.f, 10.f}, 4.f), curvedEdges);
    checkShape("vertical", line({10.f, 4.f}, {10.f, 26.f}, 4.f), curvedEdges);
    checkShape("diagonal", line({4.f, 4.f}, {34.f, 25.f}, 4.f), curvedEdges);
    checkShape(
        "shorter than thick", line({10.f, 10.f}, {14.f, 10.f}, 9.f), curvedEdges);
    checkShape("one point", line({4.f, 10.f}, {34.f, 10.f}, 1.f), curvedEdges);
    checkShape(
        "one point on a row", line({4.f, 10.5f}, {34.f, 10.5f}, 1.f), thinCapEdges);
    checkShape(
        "one point, diagonal", line({4.f, 4.f}, {34.f, 25.f}, 1.f), thinCapEdges);
    checkShape("half a point", line({4.f, 10.f}, {34.f, 10.f}, 0.5f), curvedEdges);
    checkShape("half a point on a row",
               line({4.f, 10.5f}, {34.f, 10.5f}, 0.5f),
               underAPixelEdges);
    checkShape("half a point, diagonal",
               line({4.f, 4.f}, {34.f, 25.f}, 0.5f),
               thinCapEdges);
};

auto tNoLine = test("CanvasPaint/emptyShapesDrawNothing") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {inBlack(
        [](UI::Graphics& g)
        {
            g.drawLine({5.f, 5.f}, {5.f, 5.f}, 4.f);
            g.drawLine({5.f, 5.f}, {25.f, 5.f}, 0.f);
            g.drawLine({5.f, 5.f}, {25.f, 5.f}, -2.f);
            g.drawRect(shapeBox, 0.f);
            g.drawRect(shapeBox, -1.f);
            g.drawRoundedRect({5.f, 5.f, 0.f, 10.f}, 3.f, 2.f);
            g.fillRoundedRect({5.f, 5.f, 10.f, -4.f}, 3.f);
        })};

    auto image = fixture.render();
    check(Testing::countPixels(image,
                               [](const Color& c)
                               { return !Testing::isNearColor(c, Color::white()); })
          == 0);
};

auto tClips = test("CanvasPaint/clipsMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto clipped = [](const Rect& clip, const CornerRadii& radii)
    {
        return inBlack(
            [=](UI::Graphics& g)
            {
                g.reduceClipRegion(clip, radii);
                g.fillRect({0.f, 0.f, 40.f, 30.f});
            });
    };
    auto halfway = Rect {10.5f, 20.25f, 40.f, 30.f};
    auto fractional = Rect {4.3f, 5.6f, 20.5f, 12.2f};

    checkShape("whole clip", clipped(shapeBox, {}), exactEdges);
    checkShape("fractional clip", clipped(fractional, {}), exactEdges);
    checkShape(
        "fractional clip, moved", clipped(fractional, {}), exactEdges, halfway);
    checkShape(
        "rounded clip", clipped(shapeBox, CornerRadii::all(6.f)), curvedEdges);
    checkShape("rounded clip corners",
               clipped(shapeBox, {0.f, 12.f, 8.f, 2.f}),
               curvedEdges);
    checkShape("rounded clip, fractional",
               clipped(fractional, CornerRadii::all(4.f)),
               curvedEdges);
    checkShape("rounded clip, moved",
               clipped(shapeBox, CornerRadii::all(6.f)),
               curvedEdges,
               halfway);

    checkShape(
        "fillAll in a fractional clip",
        [=](UI::Graphics& g)
        {
            g.reduceClipRegion(fractional);
            g.fillAll(Color::black());
        },
        fractionalCornerEdges);

    checkShape(
        "nested, with state and translate",
        [](UI::Graphics& g)
        {
            g.reduceClipRegion({2.f, 2.f, 30.f, 24.f}, CornerRadii::all(8.f));

            {
                auto scope = UI::Graphics::ScopedState {g};
                g.translate(6.f, 4.f);
                g.reduceClipRegion({0.f, 0.f, 12.f, 30.f}, CornerRadii::all(5.f));
                g.reduceClipRegion({0.f, 0.f, 40.f, 14.4f});
                g.setColour(red);
                g.fillRect({-10.f, -10.f, 60.f, 60.f});
                check(g.hasClipShape());
            }

            g.setColour(blue);
            g.fillRect({20.f, 0.f, 20.f, 30.f});
            g.setColour(green);
            g.drawLine({0.f, 24.f}, {40.f, 24.f}, 4.f);
        },
        curvedEdges);
};

auto tClipState = test("CanvasPaint/clipsStayInTheirStateAndPaint") = []
{
    if (!hasDevice())
        return;

    auto everywhere = Rect {0.f, 0.f, 40.f, 30.f};
    auto fixture = Fixture {[=](UI::Graphics& g)
                            {
                                {
                                    auto scope = UI::Graphics::ScopedState {g};
                                    g.reduceClipRegion({0.f, 0.f, 10.f, 10.f});
                                    g.reduceClipRegion({20.f, 0.f, 10.f, 10.f});
                                    check(g.isClipEmpty());
                                    g.fillAll(red);
                                    g.fillRect(everywhere);
                                }

                                g.setColour(blue);
                                g.fillRect({0.f, 0.f, 20.f, 30.f});
                                g.reduceClipRegion({0.f, 0.f, 5.f, 5.f});
                            }};

    auto image = fixture.render();
    check(shows(image, 15, 25, blue));
    check(shows(image, 25, 45, blue), "the empty clip was restored");
    check(shows(image, 35, 25, Color::white()), "an empty clip draws nothing");

    fixture.content.draw = fillWith(green);
    fixture.content.repaint();
    check(shows(fixture.render(), 45, 45, green), "a paint starts unclipped");
};

auto tThirdClip = test("CanvasPaint/everyNestedRoundedClipApplies") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {
        [](UI::Graphics& g)
        {
            g.reduceClipRegion({0.f, 0.f, 40.f, 30.f}, {10.f, 0.f, 0.f, 0.f});
            g.reduceClipRegion({0.f, 0.f, 39.f, 30.f}, {0.f, 10.f, 0.f, 0.f});
            g.reduceClipRegion({0.f, 0.f, 39.f, 29.f}, {0.f, 0.f, 10.f, 0.f});
            g.fillAll(red);
        }};

    auto image = fixture.render();
    check(shows(image, 11, 21, Color::white()));
    check(shows(image, 47, 21, Color::white()));
    check(shows(image, 47, 47, Color::white()));
    check(shows(image, 11, 47, red));
};

namespace
{
using GPUWidgets::FillRule;
using GPUWidgets::LineCap;
using GPUWidgets::LineJoin;
using GPUWidgets::StrokeStyle;
using UIPath = GPUWidgets::Path;
using DrawShape = std::function<void(UI::Graphics&, const PathShape&)>;

// Where edges of one path overlap within a pixel, the normal renderer counts the
// area of each and the canvas their union; overlappingPathsTakeTheExactArea holds
// the canvas to the true area there.
constexpr auto overlappingEdges = 120;
constexpr auto slightlyOverlappingEdges = 36;
constexpr auto translucentEdges = 3;
constexpr auto meshEdges = 16;

void fillInBlack(UI::Graphics& g, const PathShape& shape)
{
    g.setColour(Color::black());
    g.fillPath(shape);
}

Scene withShape(const std::function<void(PathShape&)>& setUp,
                const DrawShape& draw = fillInBlack)
{
    return [=](Component& owner) -> Draw
    {
        auto shape = std::make_shared<PathShape>(owner);
        setUp(*shape);
        return [=](UI::Graphics& g) { draw(g, *shape); };
    };
}

Scene filling(const UIPath& path,
              FillRule rule = FillRule::NonZero,
              const DrawShape& draw = fillInBlack)
{
    return withShape([=](PathShape& shape) { shape.setPath(path, rule); }, draw);
}

Scene stroking(const UIPath& path, const StrokeStyle& style)
{
    return withShape([=](PathShape& shape) { shape.setStroke(path, style); });
}

UIPath polygon(const Vector<Point>& points, bool closed = true)
{
    auto path = UIPath {};

    for (const auto& point: points)
        path.isEmpty() ? path.moveTo(point) : path.lineTo(point);

    if (closed)
        path.close();

    return path;
}

UIPath star()
{
    return polygon(
        {{20.f, 2.f}, {29.f, 28.f}, {5.f, 11.f}, {35.f, 11.f}, {11.f, 28.f}});
}

UIPath blob()
{
    auto path = UIPath {};
    path.moveTo({5.f, 15.f});
    path.cubicTo(5.f, -4.f, 30.f, 2.f, 34.f, 12.f);
    path.quadTo(38.f, 27.f, 20.f, 24.f);
    path.cubicTo(12.f, 22.f, 9.f, 34.f, 5.f, 15.f);
    path.close();
    return path;
}

// The inner ellipse turns the same way as the outer one, and crosses the third.
UIPath ellipses()
{
    auto path = UIPath {};
    path.addEllipse({2.f, 2.f, 26.f, 26.f});
    path.addEllipse({8.f, 8.f, 13.f, 13.f});
    path.addEllipse({18.f, 9.f, 19.f, 16.f});
    return path;
}

UIPath zigzag()
{
    return polygon({{6.f, 23.f}, {14.f, 6.f}, {23.f, 23.f}, {34.f, 9.f}}, false);
}

Scene clippingTo(const UIPath& path, FillRule rule = FillRule::NonZero)
{
    auto draw = [](UI::Graphics& g, const PathShape& shape)
    {
        g.reduceClipToShape(shape);
        check(g.hasClipShape());
        g.fillAll(Color::black());
    };

    return filling(path, rule, draw);
}

int inkedPixels(const eacp::Graphics::Image& image)
{
    return Testing::countPixels(
        image,
        [](const Color& c) { return !Testing::isNearColor(c, Color::white()); });
}
} // namespace

auto tPaths = test("CanvasPaint/filledPathsMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    for (auto rule: {FillRule::NonZero, FillRule::EvenOdd})
    {
        auto named = [&](std::string_view name)
        {
            return Strings::concat(
                name, rule == FillRule::EvenOdd ? ", even-odd" : ", non-zero");
        };

        checkScene(named("curves"), filling(blob(), rule), exactEdges);
        checkScene(named("star"), filling(star(), rule), overlappingEdges);
        checkScene(named("ellipses"), filling(ellipses(), rule), overlappingEdges);
    }

    auto open = polygon({{4.f, 4.f}, {20.f, 6.f}, {9.f, 25.f}}, false);
    open.append(polygon({{22.f, 5.f}, {36.f, 14.f}, {24.f, 26.f}}, false));
    checkScene("open", filling(open), exactEdges);

    auto translucent = [](UI::Graphics& g, const PathShape& shape)
    {
        g.fillAll({0.1f, 0.7f, 0.3f, 0.25f});
        g.setColour({0.9f, 0.2f, 0.1f, 0.5f});
        g.fillPath(shape);
        g.translate(3.f, -2.f);
        g.setColour({0.2f, 0.4f, 0.8f, 0.7f});
        g.fillPath(shape);
    };
    checkScene("translucent and translated",
               filling(blob(), FillRule::NonZero, translucent),
               translucentEdges,
               {10.f, 20.f, 40.f, 30.f},
               overlappingTranslucentTolerance);

    auto halfway = Rect {10.5f, 20.25f, 40.f, 30.f};
    checkScene("moved", filling(blob()), exactEdges, halfway);

    auto meshed = [](PathShape& shape)
    {
        shape.setBacking(PathShape::Backing::Mesh);
        shape.setPath(blob());
    };
    checkScene("meshed", withShape(meshed), meshEdges);
};

auto tStrokes = test("CanvasPaint/strokedPathsMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    for (auto cap: {LineCap::Butt, LineCap::Round, LineCap::Square})
    {
        for (auto join: {LineJoin::Miter, LineJoin::Round, LineJoin::Bevel})
        {
            auto name = Strings::concat("cap ",
                                        std::to_string((int) cap),
                                        ", join ",
                                        std::to_string((int) join));
            auto hasDiscs = cap == LineCap::Round || join == LineJoin::Round;
            checkScene(name,
                       stroking(zigzag(), {5.f, cap, join}),
                       hasDiscs ? overlappingEdges : slightlyOverlappingEdges);
        }
    }

    auto dashed = GPUWidgets::dashPath(blob(), {{6.f, 4.f}, 2.f});
    checkScene("closed curve", stroking(blob(), {3.f}), overlappingEdges);
    checkScene("dashed", stroking(dashed, {3.f, LineCap::Round}), overlappingEdges);
    checkScene("one point", stroking(blob(), {1.f}), slightlyOverlappingEdges);
    checkScene("half a point", stroking(blob(), {0.5f}), slightlyOverlappingEdges);
};

namespace
{
bool isInPath(const UIPath& path, FillRule rule, Point point)
{
    auto winding = 0;

    for (const auto& sub: path.getSubPaths())
    {
        for (auto i = 0; i < sub.points.size(); ++i)
        {
            auto a = sub.points[i];
            auto b = sub.points[(i + 1) % sub.points.size()];

            if ((a.y <= point.y) == (b.y <= point.y))
                continue;

            auto along = (point.y - a.y) / (b.y - a.y);

            if (a.x + (b.x - a.x) * along > point.x)
                winding += b.y > a.y ? 1 : -1;
        }
    }

    return rule == FillRule::EvenOdd ? winding % 2 != 0 : winding != 0;
}
} // namespace

auto tOverlaps = test("CanvasPaint/overlappingPathsTakeTheExactArea") = []
{
    if (!hasDevice())
        return;

    constexpr auto sampledTolerance = 3;

    auto checkExact = [](std::string_view name, const UIPath& path, FillRule rule)
    {
        auto isCovered = [&](Point point) { return isInPath(path, rule, point); };
        auto difference = sceneDifferenceFromSampled(filling(path, rule), isCovered);
        check(difference <= sampledTolerance,
              Strings::concat(name, " is out by ", std::to_string(difference)));
    };

    auto round = StrokeStyle {5.f, LineCap::Round, LineJoin::Round};

    checkExact("star", star(), FillRule::NonZero);
    checkExact("star, even-odd", star(), FillRule::EvenOdd);
    checkExact("ellipses, even-odd", ellipses(), FillRule::EvenOdd);
    checkExact("round stroke",
               GPUWidgets::strokeToFill(zigzag(), round),
               FillRule::NonZero);
};

auto tShapeClips = test("CanvasPaint/shapeClipsMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto halfway = Rect {10.5f, 20.25f, 40.f, 30.f};

    checkScene("curves", clippingTo(blob()), exactEdges);
    checkScene("star", clippingTo(star()), overlappingEdges);
    checkScene(
        "star, even-odd", clippingTo(star(), FillRule::EvenOdd), overlappingEdges);
    checkScene("moved", clippingTo(blob()), exactEdges, halfway);

    auto nested = [](UI::Graphics& g, const PathShape& shape)
    {
        g.reduceClipRegion({1.f, 1.f, 36.f, 26.f}, CornerRadii::all(9.f));

        {
            auto scope = UI::Graphics::ScopedState {g};
            g.reduceClipRegion({0.f, 0.f, 26.f, 30.f});
            g.translate(2.f, 1.f);
            g.reduceClipToShape(shape);
            g.setColour(red);
            g.fillRect({-10.f, -10.f, 60.f, 60.f});
            g.reduceClipRegion({8.f, 8.f, 30.f, 12.f}, CornerRadii::all(5.f));
            g.setColour(blue);
            g.fillRect({-10.f, -10.f, 60.f, 60.f});
        }

        g.setColour(green);
        g.fillRect({28.f, 0.f, 12.f, 30.f});
    };
    checkScene("nested", filling(blob(), FillRule::NonZero, nested), curvedEdges);
};

auto tExactPlace = test("CanvasPaint/aPathLandsAtItsFractionalTranslate") = []
{
    if (!hasDevice())
        return;

    constexpr auto sampledTolerance = 6;

    auto ellipse = UIPath {};
    ellipse.setFlatness(0.002f);
    ellipse.addEllipse({4.f, 4.f, 30.f, 20.f});

    auto isCovered = [](Point point)
    { return std::hypot((point.x - 19.3f) / 15.f, (point.y - 14.6f) / 10.f) < 1.f; };
    auto moved = [](const DrawShape& draw)
    {
        return [draw](UI::Graphics& g, const PathShape& shape)
        {
            g.translate(0.3f, 0.6f);
            draw(g, shape);
        };
    };
    auto clip = [](UI::Graphics& g, const PathShape& shape)
    {
        g.reduceClipToShape(shape);
        g.fillAll(Color::black());
    };

    auto filled = sceneDifferenceFromSampled(
        filling(ellipse, FillRule::NonZero, moved(fillInBlack)), isCovered);
    auto clipped = sceneDifferenceFromSampled(
        filling(ellipse, FillRule::NonZero, moved(clip)), isCovered);

    check(filled <= sampledTolerance, std::to_string(filled));
    check(clipped <= sampledTolerance, std::to_string(clipped));
};

auto tShapeClipState = test("CanvasPaint/anEmptyShapeClipsEverythingOut") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {[](UI::Graphics&) {}};
    auto shape = PathShape {fixture.content};
    fixture.content.draw = [&](UI::Graphics& g)
    {
        {
            auto scope = UI::Graphics::ScopedState {g};
            g.reduceClipToShape(shape);
            check(g.isClipEmpty());
            g.fillAll(red);
            g.fillRect({0.f, 0.f, 40.f, 30.f});
            g.fillPath(shape);
        }

        check(!g.isClipEmpty());
        g.setColour(blue);
        g.fillRect({0.f, 0.f, 5.f, 5.f});
    };

    constexpr auto afterRestore = 25;
    check(inkedPixels(fixture.render()) == afterRestore, "no path");

    auto notFinite = blob();
    notFinite.lineTo({std::numeric_limits<float>::quiet_NaN(), 4.f});
    shape.setPath(notFinite);
    check(inkedPixels(fixture.render()) == afterRestore, "a path with a NaN");

    shape.setStroke(zigzag(), {0.f});
    check(inkedPixels(fixture.render()) == afterRestore, "a stroke with no width");

    shape.setPath(rect({100.f, 0.f, 10.f, 10.f}));
    check(inkedPixels(fixture.render()) == afterRestore, "a path outside");
};

auto tThirdShapeClip = test("CanvasPaint/everyNestedShapeClipApplies") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {[](UI::Graphics&) {}};
    auto first = PathShape {fixture.content};
    auto second = PathShape {fixture.content};
    auto third = PathShape {fixture.content};

    first.setPath(polygon({{10.f, 0.f}, {40.f, 0.f}, {40.f, 30.f}, {0.f, 30.f}}));
    second.setPath(polygon({{0.f, 0.f}, {30.f, 0.f}, {40.f, 30.f}, {0.f, 30.f}}));
    third.setPath(polygon({{0.f, 0.f}, {40.f, 0.f}, {40.f, 20.f}, {0.f, 30.f}}));
    third.setBacking(PathShape::Backing::Mesh);

    fixture.content.draw = [&](UI::Graphics& g)
    {
        g.reduceClipToShape(first);
        g.reduceClipToShape(second);
        g.reduceClipToShape(third);
        g.fillAll(red);
    };

    auto image = fixture.render();
    check(shows(image, 12, 22, Color::white()));
    check(shows(image, 47, 22, Color::white()));
    check(shows(image, 47, 47, Color::white()));
    check(shows(image, 30, 35, red));
};

auto tPathSetInside = test("CanvasPaint/aPathSetInsidePaintDrawsAtOnce") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {[](UI::Graphics&) {}};
    auto shape = PathShape {fixture.content};
    auto side = 10.f;
    fixture.content.draw = [&](UI::Graphics& g)
    {
        shape.setPath(rect({0.f, 0.f, side, side}));
        g.reduceClipToShape(shape);
        check(isNear(g.getClipBounds().w, side));
        g.setColour(red);
        g.fillPath(shape);
    };

    check(inkedPixels(fixture.render()) == 100);
    side = 20.f;
    fixture.content.repaint();
    check(inkedPixels(fixture.render()) == 400);
};

namespace
{
constexpr auto orange = Color {0.9f, 0.5f, 0.1f};
constexpr auto paleBlue = Color {0.2f, 0.4f, 0.8f, 0.7f};
constexpr auto paleGreen = Color {0.1f, 0.7f, 0.3f, 0.5f};

// In 8-bit steps: the host rounds once un-premultiplying the layer and once
// blending it.
constexpr auto blendTolerance = 2;

const auto triangle =
    Vector<Point> {Point {8.f, 3.f}, Point {34.f, 24.f}, Point {6.f, 22.f}};

DrawShape blendedWith(UI::BlendMode mode)
{
    return [mode](UI::Graphics& g, const PathShape& shape)
    {
        g.setColour(orange);
        g.fillRect({4.f, 5.f, 20.f, 15.f});
        g.setBlendMode(mode);
        g.setColour(paleBlue);
        g.fillPath(shape);
        g.setBlendMode(UI::BlendMode::normal);
        g.setColour(paleGreen);
        g.fillRect({20.f, 12.f, 16.f, 15.f});
    };
}

Canvas::ColorBitmap blendedDirectly(Canvas::BlendMode mode, int scale)
{
    auto canvas = Canvas::ColorCanvas {40 * scale, 30 * scale};
    auto toPixels = [&](Point point)
    { return Canvas::Point {point.x * scale, (30.0 - point.y) * scale}; };
    auto fillRect = [&](const Rect& box, const Color& colour)
    {
        auto corner = toPixels({box.x, box.bottom()});
        canvas.setFillColor(colour.r, colour.g, colour.b, colour.a);
        canvas.fillRect({corner.x, corner.y, box.w * scale, box.h * scale});
    };

    auto path = Canvas::Path {};
    for (const auto& point: triangle)
        path.isEmpty() ? path.moveTo(toPixels(point)) : path.lineTo(toPixels(point));
    path.close();

    fillRect({4.f, 5.f, 20.f, 15.f}, orange);
    canvas.setBlendMode(mode);
    canvas.setFillColor(paleBlue.r, paleBlue.g, paleBlue.b, paleBlue.a);
    canvas.fill(path);
    canvas.setBlendMode(Canvas::BlendMode::normal);
    fillRect({20.f, 12.f, 16.f, 15.f}, paleGreen);

    return canvas.getBitmap();
}

int differenceOverWhite(const eacp::Graphics::Image& image,
                        const Canvas::ColorBitmap& bitmap,
                        int scale)
{
    using Testing::byteDistance;
    auto largest = 0;

    for (auto y = 0; y < bitmap.height; ++y)
    {
        for (auto x = 0; x < bitmap.width; ++x)
        {
            auto shown = image.at(10 * scale + x, 20 * scale + y);
            auto pixel = bitmap.at(x, y);
            auto white = 255 - pixel.a;
            largest = std::max({largest,
                                byteDistance(shown.r, pixel.r + white),
                                byteDistance(shown.g, pixel.g + white),
                                byteDistance(shown.b, pixel.b + white)});
        }
    }

    return largest;
}
} // namespace

auto tBlendModes = test("CanvasPaint/blendModesMatchTheCanvasDrivenDirectly") = []
{
    if (!hasDevice())
        return;

    constexpr auto modes = (int) Canvas::BlendMode::plusLighter + 1;

    for (auto i = 0; i < modes; ++i)
    {
        auto mode = (Canvas::BlendMode) i;
        auto fixture = Fixture {[](UI::Graphics&) {}};
        fixture.content.draw =
            filling(polygon(triangle),
                    FillRule::NonZero,
                    blendedWith((UI::BlendMode) i))(fixture.content);

        for (auto scale: {1, 2})
        {
            auto difference = differenceOverWhite(
                fixture.render((float) scale), blendedDirectly(mode, scale), scale);
            check(difference <= blendTolerance,
                  Strings::concat("mode ",
                                  std::to_string(i),
                                  " differs by ",
                                  std::to_string(difference)));
        }
    }
};

auto tBlendState = test("CanvasPaint/theBlendModeStaysInItsStateAndPaint") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {[](UI::Graphics& g)
                            {
                                g.fillAll(red);
                                g.setColour(blue);

                                {
                                    auto scope = UI::Graphics::ScopedState {g};
                                    g.setBlendMode(UI::BlendMode::clear);
                                    g.fillRect({0.f, 0.f, 10.f, 10.f});
                                }

                                g.fillRect({10.f, 0.f, 10.f, 10.f});
                                g.setBlendMode(UI::BlendMode::multiply);

                                {
                                    auto scope = UI::Graphics::ScopedState {g};
                                    g.setBlendMode(UI::BlendMode::normal);
                                    g.fillRect({20.f, 0.f, 10.f, 10.f});
                                }

                                g.fillRect({30.f, 0.f, 10.f, 10.f});
                            }};

    auto image = fixture.render();
    check(shows(image, 15, 25, Color::white()), "clear shows what is behind");
    check(shows(image, 25, 25, blue), "restored to normal");
    check(shows(image, 35, 25, blue));
    check(shows(image, 45, 25, Color::black()), "restored to multiply");
    check(shows(image, 15, 35, red));

    fixture.content.draw = fillWith(green);
    fixture.content.repaint();
    check(shows(fixture.render(), 15, 25, green), "a paint starts in normal");
};

auto tBlendRefused = test("CanvasPaint/anOrdinaryComponentKeepsTheNormalMode") = []
{
    if (!hasDevice())
        return;

    auto log = Testing::LogCapture {};
    auto refusals = [&] { return log.count("Graphics::setBlendMode is only"); };

    auto recorder = Recorder {};
    recorder.g.setBlendMode(UI::BlendMode::normal);
    check(refusals() == 0);

    auto draw = [](UI::Graphics& g)
    {
        g.fillAll(red);
        g.setBlendMode(UI::BlendMode::multiply);
        g.setColour(blue);
        g.fillRect({0.f, 0.f, 20.f, 30.f});
        g.setBlendMode(UI::BlendMode::clear);
        g.fillRect({0.f, 0.f, 10.f, 30.f});
    };

    auto image = Fixture {draw, false}.render();
    check(shows(image, 15, 30, blue));
    check(shows(image, 25, 30, blue));
    check(shows(image, 45, 30, red));
    check(refusals() == 1);
};

namespace
{
// Draws with the gradient it is given, so that one flat in black shows where the
// shape's edges are.
using DrawGradient =
    std::function<void(UI::Graphics&, const PathShape&, const Gradient&)>;

const auto black = Color::black();
const auto gradientStart = Color {0.9f, 0.2f, 0.1f};
const auto gradientEnd = Color {0.1f, 0.4f, 0.9f};

int stepsBetween(const Color& p, const Color& q)
{
    auto largest =
        std::max({std::abs(p.r - q.r), std::abs(p.g - q.g), std::abs(p.b - q.b)});
    return (int) std::lround(largest * 255.f);
}

Vector<GradientStop> placedStops(const Gradient& gradient)
{
    auto stops = gradient.stops;

    for (auto& stop: stops)
        stop.position = std::clamp(stop.position, 0.f, 1.f);

    std::stable_sort(stops.begin(),
                     stops.end(),
                     [](const GradientStop& a, const GradientStop& b)
                     { return a.position < b.position; });
    return stops;
}

bool hasHardStep(const Gradient& gradient)
{
    auto stops = placedStops(gradient);

    for (auto i = 1; i < stops.size(); ++i)
        if (stops[i].position == stops[i - 1].position)
            return true;

    return gradient.spread == GradientSpread::Repeat
           && stepsBetween(stops.front().color, stops.back().color) > 0;
}

// How many device pixels the canvas's cells split one period into.
float cellsAcross(const Gradient& gradient, float scale)
{
    auto isRadial = gradient.kind == Gradient::Kind::Radial;
    auto along = isRadial ? Point {std::abs(gradient.radius), 0.f}
                          : Point {gradient.end.x - gradient.start.x,
                                   gradient.end.y - gradient.start.y};
    const auto& map = gradient.transform;
    auto length = std::hypot(map.a * along.x + map.c * along.y,
                             map.b * along.x + map.d * along.y)
                  * scale;

    if (gradient.spread == GradientSpread::Pad)
        return (float) Canvas::GradientRamp::cellCountFor(length);

    if (isRadial)
        return std::max(length, std::hypot(map.c, map.d) * along.x * scale);

    auto area = std::abs(map.getDeterminant()) * along.x * along.x
                + std::abs(map.getDeterminant()) * along.y * along.y;
    auto alongBand = std::hypot(map.c * along.x - map.a * along.y,
                                map.d * along.x - map.b * along.y);

    return area / alongBand * scale;
}

// In 8-bit steps: the canvas gives a pixel the colour at the middle of its cell of
// the gradient, a cell being about a device pixel long, then dithers it. A pixel
// that takes the other side of a hard step is up to a cell further off.
int gradientTolerance(const Gradient& gradient, float scale)
{
    constexpr auto ditherAndRounding = 2;
    auto cellsOff = hasHardStep(gradient) ? 1.5f : 0.5f;

    auto cells = cellsAcross(gradient, scale);
    auto stops = placedStops(gradient);
    auto steepest = 0.f;

    for (auto i = 1; i < stops.size(); ++i)
    {
        const auto& a = stops[i - 1];
        const auto& b = stops[i];
        auto change =
            stepsBetween(a.color, b.color) / 255.f + std::abs(a.color.a - b.color.a);

        if (b.position > a.position)
            steepest = std::max(steepest, change / (b.position - a.position));
    }

    return ditherAndRounding + (int) std::ceil(steepest * 255.f * cellsOff / cells);
}

struct ColourRange
{
    Color low;
    Color high;
};

ColourRange
    coloursAround(const eacp::Graphics::Image& image, int x, int y, int reach)
{
    auto low = image.at(x, y);
    auto high = low;
    auto right = std::min(image.width() - 1, x + reach);
    auto bottom = std::min(image.height() - 1, y + reach);

    for (auto j = std::max(0, y - reach); j <= bottom; ++j)
    {
        for (auto i = std::max(0, x - reach); i <= right; ++i)
        {
            auto c = image.at(i, j);
            low = {std::min(low.r, c.r), std::min(low.g, c.g), std::min(low.b, c.b)};
            high = {
                std::max(high.r, c.r), std::max(high.g, c.g), std::max(high.b, c.b)};
        }
    }

    return {low, high};
}

// In 8-bit steps, how far a colour is outside a range.
int stepsOutside(const ColourRange& range, const Color& colour)
{
    const auto& [low, high] = range;

    return stepsBetween(colour,
                        {std::clamp(colour.r, low.r, high.r),
                         std::clamp(colour.g, low.g, high.g),
                         std::clamp(colour.b, low.b, high.b)});
}

Gradient acrossShape()
{
    return Gradient::linear({3.f, 0.f}, gradientStart, {37.f, 0.f}, gradientEnd);
}

Gradient withStops(Gradient gradient, const Vector<GradientStop>& stops)
{
    gradient.stops = stops;
    return gradient;
}

void fillBoxWith(UI::Graphics& g, const PathShape&, const Gradient& gradient)
{
    g.setGradient(gradient);
    g.fillRect(shapeBox);
}

Scene gradientScene(const DrawGradient& draw, const Gradient& gradient)
{
    return withShape([](PathShape& shape) { shape.setPath(blob()); },
                     [=](UI::Graphics& g, const PathShape& shape)
                     { draw(g, shape, gradient); });
}

struct SceneFixture final : Fixture
{
    SceneFixture(const Scene& scene, bool onCanvas)
        : Fixture([](UI::Graphics&) {}, onCanvas)
    {
        content.draw = scene(content);
    }
};

void checkGradient(std::string_view name,
                   const DrawGradient& draw,
                   const Gradient& gradient,
                   int shapeEdges = 0,
                   int blurredSteps = 0)
{
    auto recorded = SceneFixture {gradientScene(draw, gradient), false};
    auto onCanvas = SceneFixture {gradientScene(draw, gradient), true};
    auto silhouette = SceneFixture {
        gradientScene(draw, withStops(gradient, {{black, 0.f}})), false};

    for (auto scale: {1.f, 2.f})
    {
        auto expected = recorded.render(scale);
        auto actual = onCanvas.render(scale);
        auto shape = silhouette.render(scale);
        check(inkedPixels(expected) > 0, name);

        auto tolerance = gradientTolerance(gradient, scale);
        auto difference = ShapeDifference {};

        // A step falls on whole pixels, so by either route one next to it may take
        // the colour on its other side, which the shape's edge may cut off from its
        // nearest neighbours.
        auto differenceAt = [&, hasSteps = hasHardStep(gradient)](int x, int y)
        {
            auto steps = stepsBetween(expected.at(x, y), actual.at(x, y));

            if (!hasSteps || steps <= tolerance)
                return steps;

            auto reach = isAtEdge(shape, x, y) ? 2 : 1;
            auto around = coloursAround(expected, x, y, reach);
            auto isNextToStep =
                stepsBetween(around.low, around.high) > 2 * tolerance;

            return isNextToStep ? stepsOutside(around, actual.at(x, y)) : steps;
        };

        for (auto y = 0; y < expected.height(); ++y)
        {
            for (auto x = 0; x < expected.width(); ++x)
            {
                auto& kind = isAtEdge(shape, x, y) ? difference.atEdges
                                                   : difference.elsewhere;
                kind = std::max(kind, differenceAt(x, y));
            }
        }

        auto measured = Strings::concat(name,
                                        " at scale ",
                                        std::to_string((int) scale),
                                        ": edges differ by ",
                                        std::to_string(difference.atEdges),
                                        ", the rest by ",
                                        std::to_string(difference.elsewhere));
        check(difference.elsewhere <= std::max(tolerance, blurredSteps), measured);
        check(difference.atEdges <= std::max(tolerance, shapeEdges), measured);
    }
}

bool showsSameEverywhere(const Draw& a, const Draw& b)
{
    return Testing::largestDifference(Fixture {a}.render(), Fixture {b}.render())
           == 0;
}
} // namespace

auto tGradients = test("CanvasPaint/gradientsMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto checkBox = [](std::string_view name, const Gradient& gradient)
    { checkGradient(name, fillBoxWith, gradient); };

    checkBox("horizontal", acrossShape());
    checkBox("diagonal",
             Gradient::linear({3.f, 3.f}, gradientStart, {37.f, 27.f}, gradientEnd));
    checkBox("backwards",
             Gradient::linear({37.f, 20.f}, gradientStart, {5.f, 4.f}, gradientEnd));
    checkBox("padded at both ends",
             Gradient::linear({12.f, 0.f}, gradientStart, {26.f, 0.f}, gradientEnd));
    checkBox("past the canvas",
             Gradient::linear(
                 {-300.f, -20.f}, gradientStart, {500.f, 90.f}, gradientEnd));
    checkBox(
        "radial",
        Gradient::radial({20.f, 15.f}, gradientStart, {40.f, 15.f}, gradientEnd));
    checkBox("radial, off centre and padded",
             Gradient::radial({9.f, 8.f}, gradientStart, {24.f, 14.f}, gradientEnd));

    auto negative =
        Gradient::radial({20.f, 15.f}, gradientStart, {40.f, 15.f}, gradientEnd);
    negative.radius = -negative.radius;
    checkBox("radial, negative radius", negative);

    auto placed = acrossShape();
    placed.transform = GPUWidgets::AffineTransform::rotationAbout(0.6f, {20.f, 15.f})
                           .then({1.1f, 0.2f, -0.5f, 0.9f, 3.f, 1.f});
    checkBox("transformed", placed);

    auto ellipse =
        Gradient::radial({18.f, 28.f}, gradientStart, {40.f, 28.f}, gradientEnd);
    ellipse.transform = {1.f, 0.1f, -0.2f, 0.5f, 3.f, 0.f};
    checkBox("radial, transformed", ellipse);
};

auto tGradientStops = test("CanvasPaint/gradientStopsMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto checkStops = [](std::string_view name, const Vector<GradientStop>& stops)
    {
        auto linear = withStops(acrossShape(), stops);
        auto radial =
            withStops(Gradient::radial({20.f, 15.f}, red, {40.f, 15.f}, red), stops);

        checkGradient(name, fillBoxWith, linear);
        checkGradient(Strings::concat(name, ", radial"), fillBoxWith, radial);
    };

    const auto grey = Color {0.5f, 0.5f, 0.5f};

    checkStops("one", {{orange, 0.4f}});
    checkStops("many",
               {{gradientStart, 0.f},
                {grey, 0.2f},
                {gradientEnd, 0.45f},
                {orange, 0.7f},
                {grey, 1.f}});
    checkStops("inside the ends", {{gradientStart, 0.3f}, {gradientEnd, 0.8f}});
    checkStops("hard steps",
               {{gradientStart, 0.f},
                {gradientStart, 0.3f},
                {gradientEnd, 0.3f},
                {grey, 0.65f},
                {orange, 0.65f},
                {orange, 1.f}});
    checkStops("translucent",
               {{gradientStart.withAlpha(0.2f), 0.f},
                {gradientEnd.withAlpha(0.9f), 0.5f},
                {orange.withAlpha(0.f), 1.f}});
    checkStops("unsorted",
               {{orange, 1.f}, {gradientStart, 0.f}, {gradientEnd, 0.5f}});
    checkStops("out of range",
               {{gradientStart, -0.5f}, {gradientEnd, 0.5f}, {orange, 1.8f}});
    checkStops(
        "several at the ends",
        {{black, 0.f}, {gradientStart, 0.f}, {gradientEnd, 1.f}, {black, 1.f}});

    auto padded = withStops(
        Gradient::linear({12.f, 0.f}, red, {26.f, 0.f}, red),
        {{black, -1.f}, {gradientStart, 0.f}, {gradientEnd, 1.f}, {black, 2.f}});
    checkGradient("several at padded ends", fillBoxWith, padded);
};

auto tGradientCalls = test("CanvasPaint/everyFillTakesTheGradient") = []
{
    if (!hasDevice())
        return;

    auto checkCall =
        [](std::string_view name,
           const std::function<void(UI::Graphics&, const PathShape&)>& draw,
           int edges)
    {
        auto withGradient =
            [=](UI::Graphics& g, const PathShape& shape, const Gradient& gradient)
        {
            g.setGradient(gradient);
            check(g.hasGradient());
            draw(g, shape);
        };
        auto diagonal =
            Gradient::linear({3.f, 3.f}, gradientStart, {37.f, 27.f}, gradientEnd);

        checkGradient(name, withGradient, diagonal, edges);
    };

    using G = UI::Graphics;
    using S = PathShape;
    const auto pale = Color {0.f, 1.f, 0.f, 0.3f};
    const auto six = CornerRadii::all(6.f);

    checkCall("fillAll", [](G& g, const S&) { g.fillAll(); }, exactEdges);
    checkCall(
        "fillAll with a colour",
        [=](G& g, const S&) { g.fillAll(pale); },
        exactEdges);
    checkCall(
        "a colour set afterwards",
        [=](G& g, const S&)
        {
            g.setColour(pale);
            g.fillRect(shapeBox);
        },
        exactEdges);
    checkCall(
        "a rect at a fraction",
        [](G& g, const S&) { g.fillRect({3.3f, 3.6f, 33.1f, 22.7f}); },
        fractionalCornerEdges);
    checkCall(
        "fillRoundedRect",
        [=](G& g, const S&) { g.fillRoundedRect(shapeBox, six); },
        curvedEdges);
    checkCall(
        "drawRect", [](G& g, const S&) { g.drawRect(shapeBox, 3.f); }, exactEdges);
    checkCall(
        "drawRoundedRect",
        [=](G& g, const S&) { g.drawRoundedRect(shapeBox, six, 4.f); },
        curvedEdges);
    checkCall(
        "a border past its own corner",
        [](G& g, const S&)
        {
            g.drawRoundedRect(
                shapeBox, CornerRadii::all(12.f), {2.f, 2.f, 14.f, 2.f});
        },
        curvedEdges);
    checkCall(
        "a border filling its box",
        [=](G& g, const S&)
        { g.drawRoundedRect(shapeBox, six, BorderWidths::all(12.f)); },
        curvedEdges);
    checkCall(
        "drawLine",
        [](G& g, const S&) { g.drawLine({4.f, 4.f}, {34.f, 25.f}, 5.f); },
        curvedEdges);
    checkCall(
        "fillPath", [](G& g, const S& shape) { g.fillPath(shape); }, exactEdges);
    checkCall(
        "inside clips",
        [=](G& g, const S& shape)
        {
            g.reduceClipRegion({2.f, 5.f, 34.f, 20.f}, six);
            g.reduceClipToShape(shape);
            g.fillAll();
        },
        exactEdges);
};

auto tGradientState = test("CanvasPaint/gradientsStayInTheirSpaceAndState") = []
{
    if (!hasDevice())
        return;

    auto checkDraw = [](std::string_view name, const DrawGradient& draw)
    { checkGradient(name, draw, acrossShape()); };

    checkDraw("translated before",
              [](UI::Graphics& g, const PathShape&, const Gradient& gradient)
              {
                  g.translate(4.5f, 2.f);
                  g.setGradient(gradient);
                  g.fillRect({0.f, 0.f, 30.f, 20.f});
              });
    checkDraw("translated after",
              [](UI::Graphics& g, const PathShape&, const Gradient& gradient)
              {
                  g.setGradient(gradient);
                  g.translate(8.f, 2.f);
                  g.fillRect({0.f, 0.f, 30.f, 20.f});
              });
    checkDraw("saved and restored",
              [](UI::Graphics& g, const PathShape&, const Gradient& gradient)
              {
                  g.setColour(gradient.stops.front().color);

                  {
                      auto scope = UI::Graphics::ScopedState {g};
                      g.setGradient(gradient);

                      {
                          auto inner = UI::Graphics::ScopedState {g};
                          g.setGradient(
                              withStops(gradient, {gradient.stops.front()}));
                          g.fillRect({3.f, 3.f, 34.f, 5.f});
                          g.clearGradient();
                          check(!g.hasGradient());
                          g.fillRect({3.f, 8.f, 34.f, 5.f});
                      }

                      check(g.hasGradient());
                      g.fillRect({3.f, 13.f, 34.f, 7.f});
                  }

                  check(!g.hasGradient());
                  g.fillRect({3.f, 20.f, 34.f, 7.f});
              });

    auto fixture = Fixture {[](UI::Graphics& g) { g.setGradient(acrossShape()); }};
    fixture.render();
    fixture.content.draw = [](UI::Graphics& g)
    {
        check(!g.hasGradient());
        g.setColour(blue);
        g.fillRect(shapeBox);
    };
    fixture.content.repaint();
    check(shows(fixture.render(), 20, 30, blue), "a paint starts with no gradient");
};

// A gradient of one colour against that colour.
auto tGradientBlend =
    test("CanvasPaint/aGradientBlendsAndHasEdgesLikeAPlainColour") = []
{
    if (!hasDevice())
        return;

    for (auto mode: {UI::BlendMode::normal,
                     UI::BlendMode::multiply,
                     UI::BlendMode::destinationOut,
                     UI::BlendMode::copy,
                     UI::BlendMode::clear})
    {
        auto blended = [=](const Draw& setInk)
        {
            return [=](UI::Graphics& g)
            {
                g.fillAll({0.4f, 0.8f, 0.6f});
                g.setBlendMode(mode);
                setInk(g);
                g.fillRoundedRect({2.3f, 3.f, 20.f, 24.f}, 8.f);
                g.fillRect({24.3f, 3.6f, 12.1f, 8.7f});
                g.drawLine({25.f, 17.f}, {36.f, 26.f}, 1.f);
            };
        };

        auto withColour = blended([](UI::Graphics& g) { g.setColour(paleBlue); });
        auto withGradient =
            blended([](UI::Graphics& g)
                    { g.setGradient(withStops(acrossShape(), {{paleBlue, 0.f}})); });

        auto difference = Testing::largestDifference(
            Fixture {withColour}.render(), Fixture {withGradient}.render());
        check(difference <= blendTolerance,
              Strings::concat("mode ",
                              std::to_string((int) mode),
                              " differs by ",
                              std::to_string(difference)));
    }

    auto varied = Fixture {
        [](UI::Graphics& g)
        {
            g.fillAll(Color {1.f, 1.f, 0.f});
            g.setBlendMode(UI::BlendMode::multiply);
            g.setGradient(Gradient::linear({10.f, 0.f}, red, {30.f, 0.f}, green));
            g.fillAll();
        }};
    auto image = varied.render();
    check(shows(image, 15, 35, red));
    check(shows(image, 45, 35, green));
};

auto tGradientDegenerate = test("CanvasPaint/aDegenerateGradientIsNotAHole") = []
{
    if (!hasDevice())
        return;

    auto log = Testing::LogCapture {};
    auto flatReports = [&] { return log.count("is drawn in one colour"); };
    auto fillWithGradient = [](const Gradient& gradient)
    {
        return [=](UI::Graphics& g)
        {
            g.setColour(green);
            g.setGradient(gradient);
            g.fillAll();
        };
    };

    auto point = Gradient::linear({5.f, 5.f}, red, {5.f, 5.f}, blue);
    auto noRadius = Gradient::radial({5.f, 5.f}, red, {5.f, 5.f}, blue);
    auto noStops = withStops(acrossShape(), {});
    auto singular = acrossShape();
    singular.transform = {1.f, 1.f, 1.f, 1.f, 0.f, 0.f};

    for (const auto& gradient: {point, noRadius, noStops, singular})
    {
        auto draw = fillWithGradient(gradient);
        check(routeDifference(draw, 1.f, {10.f, 20.f, 40.f, 30.f}) == 0);
        check(showsSameEverywhere(draw, fillWith(green)), "the current colour");
    }

    auto tiny = Gradient::radial({-5.f, 5.f}, red, {-4.99f, 5.f}, blue);
    auto tinyDraw = fillWithGradient(tiny);
    check(routeDifference(tinyDraw, 1.f, {10.f, 20.f, 40.f, 30.f})
          <= routeTolerance);
    check(flatReports() == 0);

    auto squashed = Gradient::radial({0.f, 0.f}, red, {40.f, 0.f}, blue);
    squashed.transform = {1.f, 0.f, 0.f, 0.001f, 0.f, -5.f};
    auto tooLong = Gradient::linear({0.f, 0.f}, red, {1e8f, 0.f}, blue);
    auto tooFar = Gradient::linear({5.f, 0.f}, red, {5.000002f, 0.f}, blue);
    auto tooLongRadial = Gradient::radial({0.f, 0.f}, red, {1e8f, 0.f}, blue);
    auto notFinite = acrossShape();
    notFinite.stops = {{red, 0.f}, {blue, 1.f}};
    notFinite.transform.tx = std::numeric_limits<float>::quiet_NaN();
    auto reports = 0;

    for (const auto& gradient: {squashed, tooLong, tooFar, tooLongRadial, notFinite})
    {
        auto draw = fillWithGradient(gradient);
        check(showsSameEverywhere(draw, fillWith(blue)), "the last colour");
        ++reports;
        check(flatReports() == reports, std::to_string(reports));
    }
};

namespace
{
Gradient withSpread(Gradient gradient, GradientSpread spread)
{
    gradient.spread = spread;
    return gradient;
}

void checkRepeated(std::string_view name,
                   const Gradient& gradient,
                   const DrawGradient& draw = fillBoxWith,
                   int blurredSteps = 0)
{
    checkGradient(Strings::concat(name, ", repeated"),
                  draw,
                  withSpread(gradient, GradientSpread::Repeat),
                  0,
                  blurredSteps);
    checkGradient(Strings::concat(name, ", reflected"),
                  draw,
                  withSpread(gradient, GradientSpread::Reflect),
                  0,
                  blurredSteps);
}

Draw fillAllWith(const Gradient& gradient)
{
    return [=](UI::Graphics& g)
    {
        g.setColour(green);
        g.setGradient(gradient);
        check(g.hasGradient());
        g.fillAll();
    };
}

const auto acrossMiddle =
    Gradient::linear({15.f, 0.f}, gradientStart, {24.f, 0.f}, gradientEnd);
const auto aroundMiddle =
    Gradient::radial({18.f, 14.f}, gradientStart, {26.f, 14.f}, gradientEnd);
} // namespace

auto tRepeated = test("CanvasPaint/repeatedGradientsMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    checkRepeated("horizontal", acrossMiddle);
    checkRepeated(
        "vertical",
        Gradient::linear({0.f, 11.f}, gradientStart, {0.f, 17.f}, gradientEnd));
    checkRepeated(
        "backwards",
        Gradient::linear({22.3f, 15.f}, gradientStart, {13.1f, 9.f}, gradientEnd));
    checkRepeated(
        "diagonal",
        Gradient::linear({16.f, 12.f}, gradientStart, {25.f, 19.f}, gradientEnd));
    checkRepeated("starting far away",
                  Gradient::linear(
                      {-9000.f, 0.f}, gradientStart, {-8989.f, 0.f}, gradientEnd));
    checkRepeated(
        "longer than the canvas",
        Gradient::linear({20.f, 0.f}, gradientStart, {420.f, 90.f}, gradientEnd));
    checkRepeated("radial", aroundMiddle);
    checkRepeated(
        "radial, centred outside",
        Gradient::radial({-30.f, 60.f}, gradientStart, {-20.f, 60.f}, gradientEnd));

    auto placed = acrossMiddle;
    placed.transform = GPUWidgets::AffineTransform::rotationAbout(0.6f, {20.f, 15.f})
                           .then({1.1f, 0.2f, -0.5f, 0.9f, 3.f, 1.f});
    checkRepeated("transformed", placed);

    auto ellipse = aroundMiddle;
    ellipse.transform = {1.f, 0.1f, -0.2f, 0.6f, 3.f, 6.f};
    checkRepeated("radial, transformed", ellipse);

    auto tall = aroundMiddle;
    tall.transform = {0.5f, 0.f, 0.f, 1.5f, 9.f, -7.f};
    checkRepeated("radial, taller than wide", tall);
};

auto tRepeatedStops = test("CanvasPaint/repeatedStopsMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto checkStops = [](std::string_view name, const Vector<GradientStop>& stops)
    {
        checkRepeated(name, withStops(acrossMiddle, stops));
        checkRepeated(Strings::concat(name, ", radial"),
                      withStops(aroundMiddle, stops));
    };

    const auto grey = Color {0.5f, 0.5f, 0.5f};

    checkStops("one", {{orange, 0.4f}});
    checkStops("inside the ends", {{gradientStart, 0.3f}, {gradientEnd, 0.8f}});
    checkStops("hard steps",
               {{gradientStart, 0.f},
                {gradientStart, 0.3f},
                {gradientEnd, 0.3f},
                {grey, 0.65f},
                {orange, 0.65f},
                {orange, 1.f}});
    checkStops("translucent",
               {{gradientStart.withAlpha(0.2f), 0.f},
                {gradientEnd.withAlpha(0.9f), 0.5f},
                {orange.withAlpha(0.f), 1.f}});
    checkStops("unsorted and out of range",
               {{orange, 1.8f}, {gradientStart, -0.5f}, {gradientEnd, 0.5f}});

    // The normal renderer's ramp blends the black at the very ends some way into
    // its last 1/255 of a period.
    constexpr auto blackBlended = 27;
    auto blackEnds = Vector<GradientStop> {
        {black, 0.f}, {gradientStart, 0.f}, {gradientEnd, 1.f}, {black, 1.f}};

    checkRepeated("several at the ends",
                  withStops(acrossMiddle, blackEnds),
                  fillBoxWith,
                  blackBlended);
    checkRepeated("several at the ends, radial",
                  withStops(aroundMiddle, blackEnds),
                  fillBoxWith,
                  blackBlended);
};

auto tRepeatedExact = test("CanvasPaint/repeatedPixelsTakeTheirOwnColour") = []
{
    if (!hasDevice())
        return;

    constexpr auto ditherAndRounding = 2;

    auto across =
        Gradient::linear({13.f, 0.f}, gradientStart, {18.f, 0.f}, gradientEnd);
    auto down =
        Gradient::linear({0.f, 19.f}, gradientStart, {0.f, 14.f}, gradientEnd);
    auto stripes = withStops(
        across,
        {{red, 0.f}, {red, 0.4f}, {blue, 0.4f}, {blue, 0.8f}, {green, 0.8f}});

    for (const auto& gradient: {across, down, stripes})
        for (auto spread: {GradientSpread::Repeat, GradientSpread::Reflect})
            for (auto scale: {1.f, 2.f})
                check(routeDifference(fillAllWith(withSpread(gradient, spread)),
                                      scale,
                                      {10.f, 20.f, 40.f, 30.f})
                      <= ditherAndRounding);
};

auto tRepeatedPlace = test("CanvasPaint/repeatedGradientsFollowTheDraw") = []
{
    if (!hasDevice())
        return;

    auto translated = [](UI::Graphics& g, const PathShape&, const Gradient& gradient)
    {
        g.translate(4.5f, 2.f);
        g.setGradient(gradient);
        g.translate(6.f, 3.f);
        g.fillRect({0.f, 0.f, 24.f, 18.f});
    };
    auto clipped = [](UI::Graphics& g, const PathShape&, const Gradient& gradient)
    {
        g.setGradient(gradient);
        g.saveState();
        g.reduceClipRegion({4.f, 3.f, 9.f, 20.f});
        g.fillAll();
        g.restoreState();
        g.reduceClipRegion({21.f, 6.f, 12.f, 11.f});
        g.fillAll();
    };
    auto pastTheBounds =
        [](UI::Graphics& g, const PathShape&, const Gradient& gradient)
    {
        g.setGradient(gradient);
        g.fillRect({-1e6f, -1e6f, 2e6f, 2e6f});
    };

    for (const auto& gradient: {acrossMiddle, aroundMiddle})
    {
        checkRepeated("translated", gradient, translated);
        checkRepeated("clipped", gradient, clipped);
        checkRepeated("past the bounds", gradient, pastTheBounds);

        auto repeated = withSpread(gradient, GradientSpread::Repeat);
        auto inPieces = [=](UI::Graphics& g)
        {
            g.setGradient(repeated);
            g.fillRect({0.f, 0.f, 40.f, 7.f});
            g.fillRect({0.f, 7.f, 11.f, 23.f});
            g.fillRect({11.f, 7.f, 29.f, 23.f});
        };
        auto whole = Fixture {fillAllWith(repeated)};
        auto pieces = Fixture {inPieces};
        constexpr auto dither = 1;

        check(Testing::largestDifference(whole.render(), pieces.render()) <= dither,
              "pieces of a fill meet");
    }
};

auto tRepeatedFine = test("CanvasPaint/periodsUnderAPixelTakeTheirAverage") = []
{
    if (!hasDevice())
        return;

    auto log = Testing::LogCapture {};
    auto line = Gradient::linear({5.f, 0.f}, red, {5.37f, 0.f}, blue);
    auto rings = Gradient::radial({21.f, 13.f}, red, {21.37f, 13.f}, blue);
    auto uneven = withStops(line, {{red, 0.f}, {red, 0.25f}, {blue, 0.25f}});
    auto fading = withStops(line, {{red.withAlpha(0.f), 0.f}, {blue, 1.f}});
    auto finest = Gradient::linear({5.f, 0.f}, red, {5.00002f, 0.f}, blue);

    struct Case
    {
        Gradient gradient;
        Color average;
    };

    auto purple = Color {0.5f, 0.f, 0.5f};
    auto fadedPurple = Color {1.f / 3.f, 0.f, 2.f / 3.f, 0.5f};

    for (auto spread: {GradientSpread::Repeat, GradientSpread::Reflect})
    {
        for (const auto& [gradient, average]:
             {Case {line, purple},
              Case {rings, purple},
              Case {uneven, Color {0.25f, 0.f, 0.75f}},
              Case {fading, fadedPurple},
              Case {finest, purple}})
        {
            auto draw = fillAllWith(withSpread(gradient, spread));
            auto difference = Testing::largestDifference(
                Fixture {draw}.render(), Fixture {fillWith(average)}.render());
            check(difference <= 1, std::to_string(difference));
        }

        for (const auto& gradient: {line, rings, uneven, fading})
        {
            auto draw = fillAllWith(withSpread(gradient, spread));
            auto recorded = Fixture {draw, false}.render();
            auto onCanvas = Fixture {draw}.render();
            auto apart = 0.f;

            for (auto y = 20; y < 50; ++y)
                for (auto x = 10; x < 50; ++x)
                    apart += recorded.at(x, y).b - onCanvas.at(x, y).b;

            check(std::abs(apart) / (40.f * 30.f) < 0.05f, std::to_string(apart));
        }
    }

    check(log.count("eacp: ") == 0);
};

auto tRepeatedBadInput = test("CanvasPaint/repeatedBadInputStaysBounded") = []
{
    if (!hasDevice())
        return;

    constexpr auto infinite = std::numeric_limits<float>::infinity();
    constexpr auto notANumber = std::numeric_limits<float>::quiet_NaN();

    auto log = Testing::LogCapture {};
    auto flatReports = [&] { return log.count("is drawn in one colour"); };
    auto line = Gradient::linear({5.f, 0.f}, red, {25.f, 0.f}, blue);
    auto rings = Gradient::radial({5.f, 5.f}, red, {25.f, 5.f}, blue);

    auto badTransform = line;
    badTransform.transform.tx = notANumber;
    auto badStart = line;
    badStart.start.x = infinite;
    auto badEnd = line;
    badEnd.end.y = notANumber;
    auto badCentre = rings;
    badCentre.start.y = notANumber;
    auto badRadius = rings;
    badRadius.radius = infinite;
    auto farRings = rings;
    farRings.start.x = 1e7f;
    auto purple = Fixture {fillWith({0.5f, 0.f, 0.5f})}.render();

    for (auto spread: {GradientSpread::Repeat, GradientSpread::Reflect})
    {
        for (const auto& gradient:
             {badTransform, badStart, badEnd, badCentre, badRadius, farRings})
        {
            auto before = flatReports();
            auto image =
                Fixture {fillAllWith(withSpread(gradient, spread))}.render();
            check(Testing::largestDifference(image, purple) <= 1, "the average");
            check(flatReports() == before + 1);
        }

        auto reports = flatReports();
        auto endless = Gradient::linear({-1.f, 0.f}, red, {1e8f, 0.f}, blue);
        auto endlessRings = Gradient::radial({0.f, 0.f}, red, {1e8f, 0.f}, blue);

        for (const auto& gradient: {endless, endlessRings})
            check(showsSameEverywhere(fillAllWith(withSpread(gradient, spread)),
                                      fillWith(red)));

        auto badStops =
            withStops(line,
                      {{red, notANumber},
                       {blue, infinite},
                       {{notANumber, infinite, -infinite, notANumber}, 0.5f}});
        Fixture {fillAllWith(withSpread(badStops, spread))}.render();
        check(flatReports() == reports);
    }
};

auto tRepeatedLarge = test("CanvasPaint/aLargeCanvasOfFinePeriodsIsDrawn") = []
{
    if (!hasDevice())
        return;

    constexpr auto largeSide = 1500.f;

    auto render = [](bool onCanvas)
    {
        auto stripes =
            withSpread(Gradient::linear({701.f, 0.f}, red, {706.f, 0.f}, blue),
                       GradientSpread::Repeat);
        auto fixture = Fixture {fillAllWith(stripes), onCanvas};
        fixture.host.setBounds({0.f, 0.f, largeSide, largeSide});
        fixture.host.resized();
        fixture.content.setBounds({0.f, 0.f, largeSide, largeSide});
        return fixture.render();
    };

    check(Testing::largestDifference(render(false), render(true)) <= 2);
};
} // namespace CanvasPaintTests
