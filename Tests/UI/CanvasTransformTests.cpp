#include "CanvasPaintFixture.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/TestSupport/LogCapture.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>

using namespace nano;

namespace CanvasTransformTests
{
using namespace eacp;
using namespace eacp::UI;
using CanvasPaintTests::Draw;
using CanvasPaintTests::Fixture;
using CanvasPaintTests::inkedPixels;
using CanvasPaintTests::Painted;
using GPUWidgets::AffineTransform;
using TransparencyLayer = UI::Graphics::ScopedTransparencyLayer;
using SavedState = UI::Graphics::ScopedState;
using Picture = eacp::Graphics::Image;

namespace
{
constexpr auto notANumber = std::numeric_limits<float>::quiet_NaN();
constexpr auto infinity = std::numeric_limits<float>::infinity();
constexpr auto quarterTurn = std::numbers::pi_v<float> * 0.5f;

const auto blue = Color {0.f, 0.f, 1.f};
const auto red = Color {1.f, 0.f, 0.f};
const auto unevenRadii = CornerRadii {1.f, 4.f, 0.f, 3.f};

// In 8-bit steps. A gradient's place in its ramp can round to the next dither step
// where the same transform is composed another way.
constexpr auto ditherTolerance = 1;

// The canvas's bytes against what the host shows of them over white.
constexpr auto compositeTolerance = 1;

// For edges over something: an image is blended and then cut to its outline, each
// rounded to a byte; a fill's coverage scales its colour before the blend.
constexpr auto edgeOverTolerance = 1;

using Render = std::function<Picture(float scale)>;

void checkSameRender(std::string_view name,
                     const Render& expected,
                     const Render& actual,
                     int allowed)
{
    for (auto scale: {1.f, 2.f})
    {
        auto wanted = expected(scale);
        auto drawn = actual(scale);
        auto where =
            Strings::concat(name, " at a scale of ", std::to_string((int) scale));

        check(inkedPixels(wanted) > 0, Strings::concat(where, " draws something"));

        auto difference = Testing::largestDifference(wanted, drawn);
        check(difference <= allowed,
              Strings::concat(where, " differs by ", std::to_string(difference)));
    }
}

Render rendered(const Draw& draw)
{
    return [=](float scale) { return Fixture {draw}.render(scale); };
}

void checkSame(std::string_view name,
               const Draw& expected,
               const Draw& actual,
               int allowed = 0)
{
    checkSameRender(name, rendered(expected), rendered(actual), allowed);
}

struct LayerScene
{
    Rect bounds;
    Draw content;
    std::function<void(UI::Graphics&, const Layer&)> draw;
    AffineTransform ownTransform {};
};

Render rendered(const LayerScene& scene)
{
    return [=](float scale)
    {
        auto fixture = Fixture {[](UI::Graphics&) {}};
        auto drawn = Layer {fixture.content};
        drawn.setBounds(scene.bounds);
        drawn.setTransform(scene.ownTransform);
        drawn.onPaint = scene.content;
        fixture.content.draw = [&](UI::Graphics& g) { scene.draw(g, drawn); };

        return fixture.render(scale);
    };
}

void checkDrawsNothing(std::string_view name, const Draw& draw)
{
    check(inkedPixels(Fixture {draw}.render()) == 0,
          Strings::concat(name, " draws nothing"));
}

using DrawDirectly =
    std::function<void(CanvasGPU::ComputeColorCanvas&, const Canvas::Transform&)>;

// Against a canvas of the component's size, with the map from its points.
void checkAgainstCanvas(std::string_view name,
                        const DrawDirectly& expected,
                        const Draw& actual)
{
    for (auto scale: {1, 2})
    {
        auto canvas = CanvasGPU::ComputeColorCanvas {
            40 * scale, 30 * scale, CanvasGPU::Backend::device};
        expected(canvas,
                 {(double) scale, 0.0, 0.0, -(double) scale, 0.0, 30.0 * scale});

        auto bitmap = canvas.getBitmap();
        auto image = Fixture {actual}.render((float) scale);
        auto largest = 0;
        auto inked = 0;

        for (auto y = 0; y < bitmap.height; ++y)
        {
            for (auto x = 0; x < bitmap.width; ++x)
            {
                auto shown = image.at(10 * scale + x, 20 * scale + y);
                auto pixel = bitmap.at(x, y);
                auto under = 255 - pixel.a;
                inked += pixel.a > 0 ? 1 : 0;
                largest =
                    std::max({largest,
                              Testing::byteDistance(shown.r, pixel.r + under),
                              Testing::byteDistance(shown.g, pixel.g + under),
                              Testing::byteDistance(shown.b, pixel.b + under)});
            }
        }

        check(inked > 0, Strings::concat(name, " draws something"));
        check(largest <= compositeTolerance,
              Strings::concat(name,
                              " at a scale of ",
                              std::to_string(scale),
                              " differs by ",
                              std::to_string(largest)));
    }
}

Canvas::Transform inDoubles(const AffineTransform& map)
{
    return {map.a, map.b, map.c, map.d, map.tx, map.ty};
}

Canvas::Path boxPath(const Rect& box)
{
    auto path = Canvas::Path {};
    path.addRect({box.x, box.y, box.w, box.h});
    return path;
}

void fillBox(UI::Graphics& g, const Rect& box, const Color& colour = Color::black())
{
    g.setColour(colour);
    g.fillRect(box);
}

Draw boxIn(const Rect& box, const Color& colour = Color::black())
{
    return [=](UI::Graphics& g) { fillBox(g, box, colour); };
}

// Turns the component about (20, 15), which takes whole points to whole points.
void turnComponent(UI::Graphics& g)
{
    g.rotate(quarterTurn, {20.f, 15.f});
}

// Where turnComponent puts it.
Rect turned(const Rect& box)
{
    return {35.f - box.bottom(), box.x - 5.f, box.h, box.w};
}

CornerRadii turnedRadii(const CornerRadii& radii)
{
    return {radii.bottomLeft, radii.topLeft, radii.topRight, radii.bottomRight};
}

constexpr auto thirtyDegrees = std::numbers::pi_v<float> / 6.f;

void turnBy30Degrees(UI::Graphics& g)
{
    g.rotate(thirtyDegrees, {20.f, 15.f});
}

// Of many colours and alphas.
Picture makePattern(int width, int height)
{
    auto picture = Picture {width, height};

    for (auto y = 0; y < height; ++y)
        for (auto x = 0; x < width; ++x)
            picture.set(x,
                        y,
                        {(float) ((x * 7 + y * 3) % 11) / 10.f,
                         (x / 2 + y / 3) % 2 == 0 ? 0.9f : 0.1f,
                         (float) y / (float) height,
                         (float) (1 + (x + y * 5) % 8) / 8.f});

    return picture;
}

Picture makePlain(const Color& colour)
{
    auto picture = Picture {8, 8};

    for (auto y = 0; y < 8; ++y)
        for (auto x = 0; x < 8; ++x)
            picture.set(x, y, colour);

    return picture;
}

// As turnComponent turns what is drawn.
Picture turnedPicture(const Picture& picture)
{
    auto result = Picture {picture.height(), picture.width()};

    for (auto y = 0; y < picture.height(); ++y)
        for (auto x = 0; x < picture.width(); ++x)
            result.set(picture.height() - 1 - y, x, picture.at(x, y));

    return result;
}

void drawPictures(UI::Graphics& g, const ImageRef& image, const Layer& drawn)
{
    const auto area = Rect {-6.f, -4.f, 17.f, 13.f};
    const auto source = Rect {2.f, 1.f, 8.f, 7.f};

    g.drawImage(image, area, 0.5f);
    g.drawImage(image, source, area, {area, CornerRadii::all(3.f)});
    g.drawLayer(drawn);
}

Rect doubled(const Rect& box)
{
    return {box.x * 2.f, box.y * 2.f, box.w * 2.f, box.h * 2.f};
}

CornerRadii doubledRadii(const CornerRadii& radii)
{
    return {radii.topLeft * 2.f,
            radii.topRight * 2.f,
            radii.bottomRight * 2.f,
            radii.bottomLeft * 2.f};
}

Gradient sideways(float width)
{
    return Gradient::linear({0.f, 0.f}, red, {width, 0.f}, blue);
}

AffineTransform slant()
{
    return AffineTransform::rotation(0.4f)
        .then(AffineTransform::skew(0.3f, 0.f))
        .then(AffineTransform::translation(9.f, 1.f));
}

void checkBounds(std::string_view name, const Rect& actual, const Rect& expected)
{
    auto isNear = [](float a, float b) { return std::abs(a - b) < 1.0e-4f; };

    check(isNear(actual.x, expected.x) && isNear(actual.y, expected.y)
              && isNear(actual.w, expected.w) && isNear(actual.h, expected.h),
          Strings::concat(name,
                          ": ",
                          std::to_string(actual.x),
                          " ",
                          std::to_string(actual.y),
                          " ",
                          std::to_string(actual.w),
                          " ",
                          std::to_string(actual.h)));
}

// Most of what a component can draw, `step` points to a unit.
void paintShapes(UI::Graphics& g, float step)
{
    auto at = [step](float x, float y, float w, float h)
    { return Rect {x * step, y * step, w * step, h * step}; };
    auto radiiOf = [step](float radius) { return CornerRadii::all(radius * step); };

    fillBox(g, at(1.f, 1.f, 5.25f, 3.5f), {0.2f, 0.7f, 0.3f, 0.6f});
    g.setColour({0.8f, 0.2f, 0.1f});
    g.fillRoundedRect(at(7.f, 1.f, 6.f, 5.f), radiiOf(1.5f));
    g.drawRoundedRect(at(1.f, 6.f, 5.f, 6.f), radiiOf(1.f), step * 0.75f);
    g.drawRect(at(14.f, 1.f, 5.f, 4.f), {step, step * 0.5f, step * 2.f, step});
    g.drawLine({step * 2.f, step * 13.f}, {step * 9.f, step * 8.f}, step * 0.5f);

    {
        auto saved = SavedState {g};
        g.setGradient(sideways(step * 20.f));
        g.fillRect(at(8.f, 8.f, 5.f, 3.f));
    }
    {
        auto saved = SavedState {g};
        g.reduceClipRegion(at(14.f, 7.f, 4.f, 4.f));
        g.fillAll({0.1f, 0.3f, 0.9f});
    }
    {
        auto layer = TransparencyLayer {g, at(9.f, 11.f, 8.f, 3.f), 0.5f};
        fillBox(g, at(9.f, 11.f, 6.f, 2.f), blue);
        fillBox(g, at(11.f, 12.f, 9.f, 2.f), red);
    }
}
} // namespace

auto tTranslationsStayExact =
    test("CanvasTransform/aTranslationDrawsAsBeforeByteForByte") = []
{
    if (!hasDevice())
        return;

    auto translated = [](UI::Graphics& g)
    {
        g.translate(1.25f, 0.5f);
        paintShapes(g, 1.5f);
    };

    checkSame("no transform",
              translated,
              [](UI::Graphics& g)
              {
                  g.addTransform({});
                  g.rotate(0.f);
                  g.scale(1.f, 1.f);
                  g.translate(1.25f, 0.5f);
                  paintShapes(g, 1.5f);
              });
    checkSame("a translation as a transform",
              translated,
              [](UI::Graphics& g)
              {
                  g.addTransform(AffineTransform::translation(1.25f, 0.5f));
                  paintShapes(g, 1.5f);
              });
    checkSame("a scale and its inverse",
              translated,
              [](UI::Graphics& g)
              {
                  g.scale(2.f, 4.f);
                  g.translate(0.625f, 0.125f);
                  g.scale(0.5f, 0.25f);
                  paintShapes(g, 1.5f);
              });
    checkSame("four quarter turns",
              translated,
              [](UI::Graphics& g)
              {
                  g.translate(1.25f, 0.5f);

                  for (auto i = 0; i < 4; ++i)
                      g.rotate(quarterTurn);

                  paintShapes(g, 1.5f);
              });
};

auto tWholePixels = test("CanvasTransform/turnsAndMirrorsLandOnWholePixels") = []
{
    if (!hasDevice())
        return;

    const auto box = Rect {8.f, 3.f, 12.f, 6.f};

    checkSame("a quarter turn",
              boxIn({26.f, 3.f, 6.f, 12.f}),
              [=](UI::Graphics& g)
              {
                  turnComponent(g);
                  fillBox(g, box);
              });
    checkSame("half a turn",
              boxIn({20.f, 21.f, 12.f, 6.f}),
              [=](UI::Graphics& g)
              {
                  g.rotate(quarterTurn * 2.f, {20.f, 15.f});
                  fillBox(g, box);
              });
    checkSame("a turn back",
              boxIn({8.f, 15.f, 6.f, 12.f}),
              [=](UI::Graphics& g)
              {
                  g.rotate(-quarterTurn, {20.f, 15.f});
                  fillBox(g, box);
              });
    checkSame("a mirror",
              boxIn({20.f, 3.f, 12.f, 6.f}),
              [=](UI::Graphics& g)
              {
                  g.translate(40.f, 0.f);
                  g.scale(-1.f, 1.f);
                  fillBox(g, box);
              });
};

auto tDoubled = test("CanvasTransform/aScaleOfTwoDrawsTheDoubledShapes") = []
{
    if (!hasDevice())
        return;

    checkSame(
        "the shapes",
        [](UI::Graphics& g) { paintShapes(g, 2.f); },
        [](UI::Graphics& g)
        {
            g.scale(2.f, 2.f);
            paintShapes(g, 1.f);
        },
        ditherTolerance);
};

auto tAgainstCanvas = test("CanvasTransform/shapesMatchTheTransformedPath") = []
{
    if (!hasDevice())
        return;

    const auto box = Rect {3.f, 4.f, 14.f, 9.f};
    const auto maps = {
        AffineTransform::rotationAbout(0.7f, {15.f, 12.f}),
        AffineTransform::skew(0.5f, 0.2f),
        slant(),
        slant()
            .then(AffineTransform::scaling(-1.2f, 0.8f))
            .then(AffineTransform::translation(38.f, 0.f)),
    };

    for (const auto& map: maps)
    {
        auto fillDirectly = [&](const Canvas::Path& path)
        {
            return [=](CanvasGPU::ComputeColorCanvas& canvas,
                       const Canvas::Transform& toCanvas)
            {
                canvas.setFillColor(0.0, 0.0, 1.0);
                canvas.fill(
                    Canvas::transformed(path, toCanvas.after(inDoubles(map))),
                    Canvas::FillRule::evenOdd);
            };
        };

        auto drawMapped = [&](const Draw& draw)
        {
            return [=](UI::Graphics& g)
            {
                g.addTransform(map);
                g.setColour(blue);
                draw(g);
            };
        };

        checkAgainstCanvas("a rect",
                           fillDirectly(boxPath(box)),
                           drawMapped([=](UI::Graphics& g) { g.fillRect(box); }));

        auto frame = boxPath(box);
        frame.addRect({5.0, 5.0, 11.0, 5.0});
        checkAgainstCanvas("a border",
                           fillDirectly(frame),
                           drawMapped([=](UI::Graphics& g)
                                      { g.drawRect(box, {2.f, 1.f, 1.f, 3.f}); }));

        auto shape = Canvas::Path {};
        shape.moveTo({4.0, 4.0});
        shape.lineTo({18.0, 6.0});
        shape.lineTo({7.0, 13.0});
        shape.close();

        auto drawPath = [=](UI::Graphics& g)
        {
            auto triangle = Painted {};
            auto path = GPUWidgets::Path {};
            path.moveTo({4.f, 4.f});
            path.lineTo({18.f, 6.f});
            path.lineTo({7.f, 13.f});
            path.close();

            auto filled = PathShape {triangle};
            filled.setPath(path);
            g.fillPath(filled);
        };
        checkAgainstCanvas("a path", fillDirectly(shape), drawMapped(drawPath));

        auto wide = Canvas::Path {};
        wide.addRoundedRect({5.0, 6.0, 10.0, 3.0}, 1.5, 1.5);
        checkAgainstCanvas(
            "a line",
            fillDirectly(wide),
            drawMapped([](UI::Graphics& g)
                       { g.drawLine({5.f, 7.5f}, {15.f, 7.5f}, 3.f); }));
    }
};

auto tOrder = test("CanvasTransform/eachTransformAppliesInsideTheOnesBefore") = []
{
    if (!hasDevice())
        return;

    checkSame("a translation, then a scale",
              boxIn({12.f, 7.f, 8.f, 6.f}),
              [](UI::Graphics& g)
              {
                  g.translate(10.f, 5.f);
                  g.scale(2.f, 2.f);
                  fillBox(g, {1.f, 1.f, 4.f, 3.f});
              });
    checkSame("a scale, then a translation",
              boxIn({8.f, 6.f, 8.f, 6.f}),
              [](UI::Graphics& g)
              {
                  g.scale(2.f, 2.f);
                  g.translate(3.f, 2.f);
                  fillBox(g, {1.f, 1.f, 4.f, 3.f});
              });
    checkSame("a translation, a turn and a scale",
              boxIn({12.f, 5.f, 6.f, 20.f}),
              [](UI::Graphics& g)
              {
                  g.translate(20.f, 0.f);
                  g.rotate(quarterTurn);
                  g.scale(2.f, 1.f);
                  fillBox(g, {2.5f, 2.f, 10.f, 6.f});
              });
};

auto tAboutACentre = test("CanvasTransform/aRotationKeepsItsCentreInPlace") = []
{
    if (!hasDevice())
        return;

    const auto box = Rect {12.f, 9.f, 16.f, 10.f};
    auto rotated = [=](UI::Graphics& g)
    {
        g.rotate(0.6f, {20.f, 14.f});
        fillBox(g, box);
    };

    checkSame(
        "translate, rotate and translate back",
        [=](UI::Graphics& g)
        {
            g.translate(20.f, 14.f);
            g.rotate(0.6f);
            g.translate(-20.f, -14.f);
            fillBox(g, box);
        },
        rotated);

    auto image = Fixture {rotated}.render();
    check(Testing::isBlack(image.at(30, 34)), "the centre stays covered");
};

auto tGradientSpace = test("CanvasTransform/aGradientKeepsTheSpaceItWasSetIn") = []
{
    if (!hasDevice())
        return;

    const auto box = Rect {8.f, 3.f, 12.f, 6.f};

    checkSame(
        "set before the turn",
        [=](UI::Graphics& g)
        {
            g.setGradient(sideways(40.f));
            g.fillRect(turned(box));
        },
        [=](UI::Graphics& g)
        {
            g.setGradient(sideways(40.f));
            turnComponent(g);
            g.fillRect(box);
        },
        ditherTolerance);
    checkSame(
        "set after the turn",
        [=](UI::Graphics& g)
        {
            g.setGradient(Gradient::linear({35.f, -5.f}, red, {35.f, 35.f}, blue));
            g.fillRect(turned(box));
        },
        [=](UI::Graphics& g)
        {
            turnComponent(g);
            g.setGradient(sideways(40.f));
            g.fillRect(box);
        },
        ditherTolerance);
    checkSame(
        "a stretched circle",
        [=](UI::Graphics& g)
        {
            auto gradient = Gradient::radial({5.f, 5.f}, red, {10.f, 5.f}, blue);
            gradient.transform = AffineTransform::scaling(3.f, 2.f);
            g.setGradient(gradient);
            g.fillRect({3.f, 2.f, 30.f, 20.f});
        },
        [=](UI::Graphics& g)
        {
            g.scale(3.f, 2.f);
            g.setGradient(Gradient::radial({5.f, 5.f}, red, {10.f, 5.f}, blue));
            g.fillRect({1.f, 1.f, 10.f, 10.f});
        },
        ditherTolerance);
};

auto tClips = test("CanvasTransform/clipsCutTheTransformedShape") = []
{
    if (!hasDevice())
        return;

    const auto box = Rect {3.f, 4.5f, 14.f, 9.f};

    auto fillSlanted = [=](const CornerRadii& radii)
    {
        return [=](UI::Graphics& g)
        {
            g.addTransform(slant());
            g.setColour(blue);
            g.fillRoundedRect(box, radii);
        };
    };
    auto fillInside = [=](const CornerRadii& radii)
    {
        return [=](UI::Graphics& g)
        {
            g.addTransform(slant());
            g.reduceClipRegion(box, radii);
            g.fillAll(blue);
        };
    };

    checkSame("a rect", fillSlanted({}), fillInside({}));
    checkSame("a rounded rect", fillSlanted(unevenRadii), fillInside(unevenRadii));

    auto drawWithDisc = [](bool isClip)
    {
        return [=](UI::Graphics& g)
        {
            auto owner = Painted {};
            auto path = GPUWidgets::Path {};
            path.addEllipse({4.f, 3.f, 15.f, 9.f});

            auto disc = PathShape {owner};
            disc.setPath(path);

            g.addTransform(slant());
            g.setColour(blue);

            if (isClip)
            {
                g.reduceClipToShape(disc);
                check(g.hasClipShape());
                checkBounds("a disc", g.getClipBounds(), path.getBounds());
                g.fillAll();
            }
            else
            {
                g.fillPath(disc);
            }
        };
    };
    checkSame("a shape", drawWithDisc(false), drawWithDisc(true));

    checkSame(
        "everything, under any transform",
        [](UI::Graphics& g) { g.fillAll(blue); },
        [](UI::Graphics& g)
        {
            g.scale(0.01f, 300.f);
            g.rotate(1.f);
            g.fillAll(blue);
        });
    checkSame("a clip kept as the transform changes",
              fillSlanted({}),
              [=](UI::Graphics& g)
              {
                  g.addTransform(slant());
                  g.reduceClipRegion(box);
                  g.addTransform(slant().inverted());
                  g.rotate(2.f);
                  g.fillAll(blue);
              });
    checkSame("an upright clip, then a turned one",
              boxIn({26.f, 3.f, 4.f, 12.f}, blue),
              [](UI::Graphics& g)
              {
                  g.reduceClipRegion({0.f, 0.f, 30.f, 30.f});
                  turnComponent(g);
                  g.reduceClipRegion({8.f, 3.f, 12.f, 6.f});
                  g.fillAll(blue);
              });
};

auto tClipBounds = test("CanvasTransform/clipBoundsAreTheSmallestBoxAround") = []
{
    if (!hasDevice())
        return;

    auto draw = [](UI::Graphics& g)
    {
        const auto box = Rect {3.f, 4.5f, 14.f, 9.f};
        const auto whole = Rect {0.f, 0.f, 40.f, 30.f};

        {
            auto saved = SavedState {g};
            g.scale(2.f, 5.f);
            checkBounds("scaled", g.getClipBounds(), {0.f, 0.f, 20.f, 6.f});
            g.translate(3.f, 1.f);
            checkBounds("then moved", g.getClipBounds(), {-3.f, -1.f, 20.f, 6.f});
        }
        {
            auto saved = SavedState {g};
            turnComponent(g);
            checkBounds("turned", g.getClipBounds(), {5.f, -5.f, 30.f, 40.f});
        }
        {
            auto saved = SavedState {g};
            g.addTransform(slant());
            g.reduceClipRegion(box);
            checkBounds("in its own space", g.getClipBounds(), box);
            g.reduceClipRegion({10.f, 0.f, 50.f, 8.f}, CornerRadii::all(1.f));
            checkBounds("cut twice", g.getClipBounds(), {10.f, 4.5f, 7.f, 3.5f});
            g.translate(1.f, 1.f);
            checkBounds("moved", g.getClipBounds(), {9.f, 3.5f, 7.f, 3.5f});
            check(!g.isClipEmpty());

            auto inner = SavedState {g};
            g.reduceClipRegion({100.f, 0.f, 5.f, 5.f});
            check(g.isClipEmpty(), "outside what is left");
            checkBounds("nothing", g.getClipBounds(), {});
        }
        {
            auto saved = SavedState {g};
            g.translate(20.f, 15.f);
            g.rotate(quarterTurn * 0.5f);
            g.reduceClipRegion({-5.f, -5.f, 10.f, 10.f});
            g.rotate(-quarterTurn * 0.5f);

            const auto reach = 5.f * std::numbers::sqrt2_v<float>;
            checkBounds("a diamond",
                        g.getClipBounds(),
                        {-reach, -reach, reach * 2.f, reach * 2.f});
            g.reduceClipRegion({reach * 0.5f, -20.f, 50.f, 40.f});
            checkBounds("its corner",
                        g.getClipBounds(),
                        {reach * 0.5f, -reach * 0.5f, reach * 0.5f, reach});
        }
        {
            auto saved = SavedState {g};
            g.scale(2.f, 2.f);
            g.reduceClipRegion({1.f, 1.f, 5.f, 5.f});
            g.scale(0.5f, 0.5f);
            checkBounds("back to points", g.getClipBounds(), {2.f, 2.f, 10.f, 10.f});
            g.reduceClipRegion({20.f, 20.f, 5.f, 5.f});
            check(g.isClipEmpty(), "an upright clip off the scaled one");
        }

        checkBounds("restored", g.getClipBounds(), whole);
        check(!g.isClipEmpty());
    };

    Fixture {draw}.render();
    Fixture {draw}.render(2.f);
};

auto tBordersAndLines = test("CanvasTransform/bordersAndLinesTurnAndStretch") = []
{
    if (!hasDevice())
        return;

    const auto box = Rect {8.f, 6.f, 18.f, 11.f};
    const auto widths = BorderWidths {1.f, 2.f, 3.f, 4.f};
    const auto turnedWidths = BorderWidths {4.f, 1.f, 2.f, 3.f};

    checkSame(
        "a border turned",
        [=](UI::Graphics& g)
        {
            g.setColour(blue);
            g.drawRoundedRect(turned(box), turnedRadii(unevenRadii), turnedWidths);
        },
        [=](UI::Graphics& g)
        {
            turnComponent(g);
            g.setColour(blue);
            g.drawRoundedRect(box, unevenRadii, widths);
        });

    // Its hole reaches past its rounded corners, which cut it.
    const auto thick = Rect {2.f, 2.f, 15.f, 10.f};
    checkSame(
        "a border drawn through a clip",
        [=](UI::Graphics& g)
        {
            g.setColour(blue);
            g.drawRoundedRect(
                doubled(thick), CornerRadii::all(10.f), {2.f, 14.f, 2.f, 2.f});
        },
        [=](UI::Graphics& g)
        {
            g.scale(2.f, 2.f);
            g.setColour(blue);
            g.drawRoundedRect(thick, CornerRadii::all(5.f), {1.f, 7.f, 1.f, 1.f});
        });
    checkSame(
        "an upright line turned",
        [](UI::Graphics& g)
        {
            g.setColour(blue);
            g.drawLine({28.f, 3.f}, {28.f, 15.f}, 2.f);
        },
        [](UI::Graphics& g)
        {
            turnComponent(g);
            g.setColour(blue);
            g.drawLine({8.f, 7.f}, {20.f, 7.f}, 2.f);
        });

    // Its corners need the clip too, under a scale that thins one side.
    checkSame(
        "a border drawn through a clip, squashed",
        [=](UI::Graphics& g)
        {
            g.scale(1.f, 0.25f);
            g.setColour(blue);
            g.reduceClipRegion({3.f, 11.f, 30.f, 76.f}, CornerRadii::all(15.f));
            g.fillRect({0.f, 0.f, 40.f, 60.f});
        },
        [=](UI::Graphics& g)
        {
            g.scale(1.f, 0.25f);
            g.setColour(blue);
            g.reduceClipRegion({0.f, 0.f, 40.f, 60.f});
            g.drawRoundedRect({3.f, 11.f, 30.f, 76.f},
                              CornerRadii::all(15.f),
                              {1.f, 60.f, 1.f, 1.f});
        });
};

auto tLayers = test("CanvasTransform/transparencyLayersCarryTheTransform") = []
{
    if (!hasDevice())
        return;

    const auto box = Rect {3.f, 4.5f, 14.f, 9.f};
    auto fillSlanted = [=](UI::Graphics& g)
    {
        g.addTransform(slant());
        fillBox(g, box, blue);
    };

    checkSame(
        "overlaps under one opacity",
        [=](UI::Graphics& g)
        {
            auto layer = TransparencyLayer {g, 0.5f};
            fillBox(g, turned({6.f, 4.f, 10.f, 8.f}), blue);
            fillBox(g, turned({12.f, 7.f, 10.f, 8.f}), red);
        },
        [=](UI::Graphics& g)
        {
            turnComponent(g);
            auto layer = TransparencyLayer {g, {6.f, 4.f, 16.f, 11.f}, 0.5f};
            fillBox(g, {6.f, 4.f, 10.f, 8.f}, blue);
            fillBox(g, {12.f, 7.f, 10.f, 8.f}, red);
        });
    checkSame("its bounds",
              fillSlanted,
              [=](UI::Graphics& g)
              {
                  g.addTransform(slant());
                  auto layer = TransparencyLayer {g, box};
                  checkBounds("inside", g.getClipBounds(), box);
                  g.fillAll(blue);
              });
    checkSame(
        "its bounds, in a shadow",
        [=](UI::Graphics& g)
        {
            g.setShadow(Color::black(), {3.f, 2.f}, 2.f);
            fillSlanted(g);
        },
        [=](UI::Graphics& g)
        {
            g.setShadow(Color::black(), {3.f, 2.f}, 2.f);
            g.addTransform(slant());
            auto layer = TransparencyLayer {g, box};
            checkBounds("inside", g.getClipBounds(), box);
            g.fillAll(blue);
        },
        1);
    checkSame(
        "its end restores the transform",
        [=](UI::Graphics& g)
        {
            fillBox(g, {2.f, 2.f, 10.f, 6.f}, red);
            fillBox(g, {20.f, 2.f, 10.f, 6.f}, blue);
        },
        [=](UI::Graphics& g)
        {
            {
                auto layer = TransparencyLayer {g};
                g.scale(2.f, 2.f);
                fillBox(g, {1.f, 1.f, 5.f, 3.f}, red);
            }
            fillBox(g, {20.f, 2.f, 10.f, 6.f}, blue);
        });
};

auto tSetShadow = test("CanvasTransform/aShadowOffsetAndBlurAreNotTransformed") = []
{
    if (!hasDevice())
        return;

    for (auto blur: {0.f, 3.f})
    {
        checkSame(
            "turned",
            [=](UI::Graphics& g)
            {
                g.setShadow(Color::black(), {5.f, 2.f}, blur);
                fillBox(g, turned({8.f, 6.f, 12.f, 6.f}), blue);
            },
            [=](UI::Graphics& g)
            {
                turnComponent(g);
                g.setShadow(Color::black(), {5.f, 2.f}, blur);
                fillBox(g, {8.f, 6.f, 12.f, 6.f}, blue);
            });
        checkSame(
            "doubled",
            [=](UI::Graphics& g)
            {
                g.setShadow(Color::black(), {5.f, 2.f}, blur);
                fillBox(g, {6.f, 6.f, 16.f, 10.f}, blue);
            },
            [=](UI::Graphics& g)
            {
                g.setShadow(Color::black(), {5.f, 2.f}, blur);
                g.scale(2.f, 2.f);
                fillBox(g, {3.f, 3.f, 8.f, 5.f}, blue);
            });
    }
};

auto tDrawShadow = test("CanvasTransform/aBoxShadowIsTransformedWithItsBox") = []
{
    if (!hasDevice())
        return;

    const auto box = Rect {10.f, 9.f, 14.f, 9.f};

    for (auto isInset: {false, true})
    {
        for (auto blur: {0.f, 4.f})
        {
            checkSame(
                "turned",
                [=](UI::Graphics& g)
                {
                    g.setColour(Color::black());
                    g.drawShadow({turned(box),
                                  turnedRadii(unevenRadii),
                                  {-2.f, 3.f},
                                  blur,
                                  1.f,
                                  isInset});
                },
                [=](UI::Graphics& g)
                {
                    turnComponent(g);
                    g.setColour(Color::black());
                    g.drawShadow({box, unevenRadii, {3.f, 2.f}, blur, 1.f, isInset});
                });
            checkSame(
                "doubled",
                [=](UI::Graphics& g)
                {
                    g.setColour(Color::black());
                    g.drawShadow({doubled({4.f, 3.f, 10.f, 7.f}),
                                  doubledRadii(unevenRadii),
                                  {4.f, 2.f},
                                  blur * 2.f,
                                  2.f,
                                  isInset});
                },
                [=](UI::Graphics& g)
                {
                    g.scale(2.f, 2.f);
                    g.setColour(Color::black());
                    g.drawShadow({{4.f, 3.f, 10.f, 7.f},
                                  unevenRadii,
                                  {2.f, 1.f},
                                  blur,
                                  1.f,
                                  isInset});
                });
        }

        checkSame(
            "stretched, by a blur of the mean scale",
            [=](UI::Graphics& g)
            {
                g.setColour(Color::black());
                g.drawShadow(
                    {{8.f, 8.f, 20.f, 12.f}, 0.f, {4.f, 2.f}, 4.f, 0.f, isInset});
            },
            [=](UI::Graphics& g)
            {
                g.scale(4.f, 1.f);
                g.setColour(Color::black());
                g.drawShadow(
                    {{2.f, 8.f, 5.f, 12.f}, 0.f, {1.f, 2.f}, 2.f, 0.f, isInset});
            });
    }

    const auto placed = Rect {4.f, 4.f, 14.f, 9.f};
    auto shadowDirectly =
        [=](CanvasGPU::ComputeColorCanvas& canvas, const Canvas::Transform& toCanvas)
    {
        auto map = toCanvas.after(inDoubles(slant()));
        auto around = Canvas::transformed(boxPath(placed), map);
        around.addRect({-1.0, -1.0, 90.0, 90.0});
        canvas.clip(around, Canvas::FillRule::evenOdd);
        canvas.fill(Canvas::transformed(boxPath({7.f, 6.f, 14.f, 9.f}), map));
    };
    checkAgainstCanvas("slanted",
                       shadowDirectly,
                       [=](UI::Graphics& g)
                       {
                           g.addTransform(slant());
                           g.setColour(Color::black());
                           g.drawShadow({placed, 0.f, {3.f, 2.f}});
                       });
};

auto tState = test("CanvasTransform/restoreStateBringsTheTransformBack") = []
{
    if (!hasDevice())
        return;

    checkSame(
        "nested states",
        [](UI::Graphics& g)
        {
            fillBox(g, {4.f, 4.f, 8.f, 6.f}, blue);
            fillBox(g, {14.f, 4.f, 8.f, 6.f}, red);
            fillBox(g, {26.f, 4.f, 8.f, 6.f}, blue);
        },
        [](UI::Graphics& g)
        {
            g.saveState();
            g.scale(2.f, 2.f);
            fillBox(g, {2.f, 2.f, 4.f, 3.f}, blue);
            g.saveState();
            g.rotate(1.f);
            g.addTransform({0.f, 0.f, 0.f, 0.f, 0.f, 0.f});
            fillBox(g, {2.f, 2.f, 4.f, 3.f}, blue);
            g.restoreState();
            fillBox(g, {7.f, 2.f, 4.f, 3.f}, red);
            g.restoreState();
            fillBox(g, {26.f, 4.f, 8.f, 6.f}, blue);
        });
};

auto tBadInput = test("CanvasTransform/aTransformWithoutAnInverseDrawsNothing") = []
{
    if (!hasDevice())
        return;

    const auto bad = {
        AffineTransform {0.f, 0.f, 0.f, 0.f, 0.f, 0.f},
        AffineTransform::scaling(1.f, 0.f),
        AffineTransform {0.1f, 0.2f, 0.3f, 0.6f, 0.f, 0.f},
        AffineTransform {notANumber, 0.f, 0.f, 1.f, 0.f, 0.f},
        AffineTransform {1.f, 0.f, 0.f, infinity, 0.f, 0.f},
        AffineTransform::translation(notANumber, 0.f),
        AffineTransform::translation(0.f, -infinity),
        AffineTransform::rotation(infinity),
        AffineTransform::scaling(1.0e-38f, 1.0e-38f),
    };

    for (const auto& transform: bad)
        checkDrawsNothing("a transform",
                          [=](UI::Graphics& g)
                          {
                              g.setShadow(Color::black(), {3.f, 3.f}, 2.f);
                              g.addTransform(transform);
                              check(g.isClipEmpty());
                              checkBounds("nothing", g.getClipBounds(), {});
                              paintShapes(g, 2.f);
                              g.fillAll(red);
                              g.scale(2.f, 2.f);
                              g.fillAll(red);
                              g.drawShadow({{4.f, 4.f, 9.f, 9.f}, 2.f, {}, 3.f});
                          });

    checkDrawsNothing("a rotation about nowhere",
                      [](UI::Graphics& g)
                      {
                          g.rotate(1.f, {notANumber, 0.f});
                          g.fillAll(red);
                      });
    checkDrawsNothing("a clip that is not finite",
                      [](UI::Graphics& g)
                      {
                          g.scale(2.f, 2.f);
                          g.reduceClipRegion({0.f, 0.f, notANumber, 5.f});
                          check(g.isClipEmpty());
                          g.fillAll(red);
                      });
};

auto tHuge = test("CanvasTransform/anExtremeScaleNeverThrows") = []
{
    if (!hasDevice())
        return;

    auto cache = ImageCache {};
    auto image = cache.get(makePattern(12, 9));

    for (auto scale: {1.0e3f, 1.0e9f, 1.0e29f})
    {
        const auto transforms = {
            AffineTransform::scaling(scale, scale),
            AffineTransform::scaling(scale, 1.f),
            AffineTransform::scaling(1.f, -scale),
            AffineTransform::scaling(scale, 1.f / scale),
            AffineTransform::scaling(1.f / scale, 1.f / scale),
            AffineTransform::rotation(0.8f).then(
                AffineTransform::scaling(scale, 1.f)),
        };

        for (const auto& transform: transforms)
        {
            for (auto isShadowed: {false, true})
            {
                auto fixture = Fixture {[](UI::Graphics&) {}};
                auto drawn = Layer {fixture.content};
                drawn.setBounds({-4.f, -3.f, 12.f, 9.f});
                drawn.onPaint = [](UI::Graphics& g) { g.fillAll(red); };

                fixture.content.draw = [&](UI::Graphics& g)
                {
                    auto owner = Painted {};
                    auto path = GPUWidgets::Path {};
                    path.addEllipse({-3.f, -4.f, 15.f, 9.f});
                    auto disc = PathShape {owner};
                    disc.setPath(path);

                    if (isShadowed)
                        g.setShadow(Color::black(), {3.f, 3.f}, 2.f);

                    g.addTransform(transform);
                    paintShapes(g, 2.f);
                    drawPictures(g, image, drawn);
                    g.fillPath(disc);
                    g.drawShadow({{-4.f, 4.f, 9.f, 9.f}, 2.f, {1.f, 1.f}, 3.f});
                    g.drawShadow(
                        {{-4.f, 4.f, 9.f, 9.f}, 2.f, {1.f, 1.f}, 3.f, 1.f, true});
                    g.reduceClipToShape(disc);
                    g.reduceClipRegion({-5.f, -5.f, 10.f, 10.f},
                                       CornerRadii::all(2.f));
                    auto layer =
                        TransparencyLayer {g, {-5.f, -5.f, 10.f, 10.f}, 0.5f};
                    g.fillAll(blue);
                };

                fixture.render(2.f);
                check(fixture.content.paints > 0);

                drawn.setTransform(transform);
                fixture.content.draw = [&](UI::Graphics& g) { g.drawLayer(drawn); };
                fixture.content.repaint();
                fixture.render(2.f);
            }
        }
    }

    checkSame(
        "a rect far larger than the component",
        [](UI::Graphics& g) { g.fillAll(blue); },
        [](UI::Graphics& g)
        {
            g.translate(20.f, 15.f);
            g.rotate(0.3f);
            g.scale(1.0e9f, 1.0e9f);
            fillBox(g, {-1.f, -1.f, 2.f, 2.f}, blue);
        });

    auto plain = cache.get(makePlain(blue));
    checkSame(
        "an image far larger than the component",
        [](UI::Graphics& g) { g.fillAll(blue); },
        [=](UI::Graphics& g)
        {
            g.translate(20.f, 15.f);
            g.rotate(0.3f);
            g.scale(1.0e6f, 1.0e6f);
            g.drawImage(plain, {-1.f, -1.f, 2.f, 2.f});
        });
};

auto tImageTurns = test("CanvasTransform/imagesTurnAndMirrorOnWholePixels") = []
{
    if (!hasDevice())
        return;

    // llvmpipe rounds a filtered texel to 8 bits after each axis, so their order shows.
    // WARP cuts the weights of 16 texels across and rounds those of the same 16 down;
    // the whole image's, at either scale, need neither.
    auto isOnLlvmpipe = CanvasPaintTests::isOnLlvmpipe();
    auto wholeAllowed = isOnLlvmpipe ? 2 : 0;
    auto allowed = isOnLlvmpipe || CanvasPaintTests::isOnWarp() ? 2 : 0;
    auto cache = ImageCache {};
    auto pattern = makePattern(16, 9);
    auto image = cache.get(pattern);
    auto turnedImage = cache.get(turnedPicture(pattern));

    const auto area = Rect {7.f, 6.f, 16.f, 9.f};
    const auto larger = Rect {6.f, 5.f, 21.f, 13.f};
    const auto source = Rect {3.f, 1.f, 10.f, 6.f};
    const auto turnedSource = Rect {2.f, 3.f, 6.f, 10.f};
    const auto radii = CornerRadii {2.f, 5.f, 0.f, 3.f};
    const auto style = ImageStyle {.tint = {0.9f, 0.6f, 1.f, 0.8f},
                                   .mix = {0.f, 1.f, 0.f, 0.3f},
                                   .opacity = 0.7f};

    checkSame(
        "a turned image",
        [=](UI::Graphics& g) { g.drawImage(turnedImage, turned(area)); },
        [=](UI::Graphics& g)
        {
            turnComponent(g);
            g.drawImage(image, area);
        },
        wholeAllowed);
    checkSame(
        "a styled part of a turned image",
        [=](UI::Graphics& g)
        { g.drawImage(turnedImage, turnedSource, turned(larger), style); },
        [=](UI::Graphics& g)
        {
            turnComponent(g);
            g.drawImage(image, source, larger, style);
        },
        allowed);
    checkSame(
        "a rounded turned image",
        [=](UI::Graphics& g)
        {
            g.setShadow(Color::black(), {3.f, 2.f}, 2.f);
            g.drawImage(turnedImage,
                        turnedSource,
                        turned(larger),
                        {turned(larger), turnedRadii(radii)});
        },
        [=](UI::Graphics& g)
        {
            g.setShadow(Color::black(), {3.f, 2.f}, 2.f);
            turnComponent(g);
            g.drawImage(image, source, larger, {larger, radii});
        },
        allowed);
    checkSame(
        "a mirrored image",
        [=](UI::Graphics& g)
        {
            g.drawImage(image,
                        {source.right(), source.y, -source.w, source.h},
                        {40.f - larger.right(), larger.y, larger.w, larger.h});
        },
        [=](UI::Graphics& g)
        {
            g.translate(40.f, 0.f);
            g.scale(-1.f, 1.f);
            g.drawImage(image, source, larger);
        });
};

auto tImageEdges = test("CanvasTransform/anImagesEdgesAreThoseOfAFill") = []
{
    if (!hasDevice())
        return;

    auto cache = ImageCache {};
    auto plain = cache.get(makePlain(blue));
    const auto whole = Rect {0.f, 0.f, 8.f, 8.f};
    const auto box = Rect {8.f, 5.f, 21.f, 14.f};
    const auto wider = Rect {8.f, 5.f, 34.f, 14.f};
    const auto around = Rect {2.f, 2.f, 40.f, 30.f};
    const auto radii = CornerRadii {2.f, 6.f, 0.f, 4.f};
    const auto leftRadii = CornerRadii {2.f, 0.f, 0.f, 4.f};

    auto isShadowed = false;
    auto within = [&](const Draw& draw)
    {
        return [=](UI::Graphics& g)
        {
            if (isShadowed)
                g.setShadow(Color::black(), {4.f, 3.f}, 3.f);

            turnBy30Degrees(g);
            g.setColour(blue);
            draw(g);
        };
    };
    auto rounded = [=](const Rect& destination, const RoundedRect& corners)
    {
        return [=](UI::Graphics& g)
        { g.drawImage(plain, whole, destination, corners); };
    };
    auto filled = [=](const Rect& area, const CornerRadii& corners)
    { return [=](UI::Graphics& g) { g.fillRoundedRect(area, corners); }; };

    for (auto shadowed: {false, true})
    {
        isShadowed = shadowed;
        auto name = std::string {shadowed ? "shadowed " : ""};

        auto allowed = shadowed ? edgeOverTolerance : 0;

        checkSame(name + "image",
                  within([=](UI::Graphics& g) { g.fillRect(box); }),
                  within([=](UI::Graphics& g) { g.drawImage(plain, box); }),
                  allowed);
        checkSame(name + "rounded image",
                  within(filled(box, radii)),
                  within(rounded(box, {box, radii})),
                  allowed);
        checkSame(name + "image rounded further in",
                  within(filled(box, radii)),
                  within(rounded(around, {box, radii})),
                  allowed);
        checkSame(name + "image shorter than its rounded shape",
                  within(filled(box, leftRadii)),
                  within(rounded(box, {wider, radii})),
                  allowed);
    }
};

auto tImagePattern = test("CanvasTransform/anImageMatchesTheCanvasItself") = []
{
    if (!hasDevice())
        return;

    auto cache = ImageCache {};
    auto image = cache.get(makePattern(24, 18));
    const auto source = Rect {2.f, 3.f, 19.f, 13.f};
    const auto area = Rect {4.f, 5.f, 27.f, 17.f};

    for (const auto& map: {AffineTransform::rotationAbout(0.5f, {18.f, 14.f}),
                           AffineTransform::skew(0.4f, 0.1f),
                           slant(),
                           AffineTransform::scaling(0.3f, 0.4f).then(slant())})
    {
        auto drawDirectly = [&](CanvasGPU::ComputeColorCanvas& canvas,
                                const Canvas::Transform& toCanvas)
        {
            auto toPixels = Canvas::Transform {toCanvas.a, 0.0, 0.0, toCanvas.a};
            auto sampled = CanvasGPU::SampledImage {};
            sampled.source = {source.x, source.y, source.w, source.h};
            sampled.destination = {area.x, area.y, area.w, area.h};
            sampled.tint = Array {0.8f, 1.f, 0.7f, 0.5f};
            sampled.mix = Array {1.f, 0.f, 0.f, 0.25f};
            sampled.transform = toPixels.after(inDoubles(map));
            check(canvas.drawSampled(image->texture, sampled));
        };

        checkAgainstCanvas("a patterned image",
                           drawDirectly,
                           [&](UI::Graphics& g)
                           {
                               g.addTransform(map);
                               g.drawImage(image,
                                           source,
                                           area,
                                           ImageStyle {.tint = {0.8f, 1.f, 0.7f},
                                                       .mix = {1.f, 0.f, 0.f, 0.25f},
                                                       .opacity = 0.5f});
                           });
    }
};

auto tLayerTurns = test("CanvasTransform/layersTurnAndMirrorOnWholePixels") = []
{
    if (!hasDevice())
        return;

    const auto bounds = Rect {7.f, 6.f, 16.f, 9.f};
    const auto corner = Rect {7.f, 6.f, 5.f, 3.f};
    const auto other = Rect {16.f, 8.f, 7.f, 4.f};

    auto content = [=](UI::Graphics& g)
    {
        fillBox(g, corner, red);
        fillBox(g, other, blue);
    };
    auto drawIt = [](UI::Graphics& g, const Layer& drawn)
    {
        turnComponent(g);
        g.drawLayer(drawn);
    };
    auto mirrored = [](const Rect& box)
    { return Rect {40.f - box.right(), box.y, box.w, box.h}; };
    auto fillPlaced = [=](auto place)
    {
        return [=](UI::Graphics& g)
        {
            fillBox(g, place(corner), red);
            fillBox(g, place(other), blue);
        };
    };

    checkSameRender("a turned layer",
                    rendered(fillPlaced(turned)),
                    rendered(LayerScene {bounds, content, drawIt}),
                    0);
    checkSameRender("a mirrored layer",
                    rendered(fillPlaced(mirrored)),
                    rendered(LayerScene {bounds,
                                         content,
                                         [](UI::Graphics& g, const Layer& drawn)
                                         {
                                             g.translate(40.f, 0.f);
                                             g.scale(-1.f, 1.f);
                                             g.drawLayer(drawn);
                                         }}),
                    0);

    // The layer's own turn undoes the painter's.
    auto back = AffineTransform::rotation(-quarterTurn)
                    .then(AffineTransform::translation(0.f, bounds.w));
    checkSameRender("a layer turned both ways",
                    rendered(
                        [=](UI::Graphics& g)
                        {
                            g.translate(35.f - bounds.y - bounds.right(),
                                        bounds.x - bounds.y - 5.f);
                            content(g);
                        }),
                    rendered(LayerScene {bounds, content, drawIt, back}),
                    0);
};

auto tLayerEdges = test("CanvasTransform/aLayersEdgesAreThoseOfAFill") = []
{
    if (!hasDevice())
        return;

    const auto bounds = Rect {8.f, 5.f, 21.f, 14.f};
    auto fillBlue = [](UI::Graphics& g) { g.fillAll(blue); };

    for (auto isShadowed: {false, true})
    {
        auto allowed = isShadowed ? edgeOverTolerance : 0;
        auto prepare = [=](UI::Graphics& g)
        {
            if (isShadowed)
                g.setShadow(Color::black(), {4.f, 3.f}, 3.f);
        };
        auto filled = [=](UI::Graphics& g)
        {
            prepare(g);
            turnBy30Degrees(g);
            fillBox(g, bounds, blue);
        };
        auto drawTurned = [=](UI::Graphics& g, const Layer& drawn)
        {
            prepare(g);
            turnBy30Degrees(g);
            g.drawLayer(drawn);
        };
        auto drawAsIs = [=](UI::Graphics& g, const Layer& drawn)
        {
            prepare(g);
            g.drawLayer(drawn);
        };
        auto own = AffineTransform::rotationAbout(
            thirtyDegrees, {20.f - bounds.x, 15.f - bounds.y});

        checkSameRender("a layer",
                        rendered(filled),
                        rendered(LayerScene {bounds, fillBlue, drawTurned}),
                        allowed);
        checkSameRender("a layer that turns itself",
                        rendered(filled),
                        rendered(LayerScene {bounds, fillBlue, drawAsIs, own}),
                        allowed);
    }
};

auto tPicturesInside = test("CanvasTransform/clipsAndLayersHoldTurnedImages") = []
{
    if (!hasDevice())
        return;

    auto cache = ImageCache {};
    auto plain = cache.get(makePlain(blue));
    const auto whole = Rect {0.f, 0.f, 8.f, 8.f};
    const auto box = Rect {8.f, 5.f, 21.f, 14.f};
    const auto cut = Rect {11.f, 2.f, 9.f, 30.f};
    const auto radii = CornerRadii::all(4.f);

    checkSame(
        "a clip",
        [=](UI::Graphics& g)
        {
            turnBy30Degrees(g);
            g.reduceClipRegion(cut);
            g.setColour(blue);
            g.fillRoundedRect(box, radii);
            fillBox(g, box, blue);
        },
        [=](UI::Graphics& g)
        {
            turnBy30Degrees(g);
            g.reduceClipRegion(cut);
            auto before = g.getClipBounds();
            g.drawImage(plain, whole, box, {box, radii});
            checkBounds("the clip after a rounded image", g.getClipBounds(), before);
            g.drawImage(plain, box);
        },
        edgeOverTolerance);
    checkSame(
        "a transparency layer",
        [=](UI::Graphics& g)
        {
            turnBy30Degrees(g);
            auto layer = TransparencyLayer {g, cut, 0.5f};
            fillBox(g, box, blue);
        },
        [=](UI::Graphics& g)
        {
            turnBy30Degrees(g);
            auto layer = TransparencyLayer {g, cut, 0.5f};
            g.drawImage(plain, box);
        });
};

auto tBadPictures = test("CanvasTransform/badImagesAndLayersDrawNothing") = []
{
    if (!hasDevice())
        return;

    auto cache = ImageCache {};
    auto image = cache.get(makePattern(12, 9));
    const auto good = Rect {2.f, 2.f, 20.f, 20.f};
    const auto corners = CornerRadii::all(3.f);

    checkDrawsNothing("a bad rectangle",
                      [=](UI::Graphics& g)
                      {
                          turnBy30Degrees(g);

                          for (const auto& bad: {Rect {notANumber, 2.f, 20.f, 20.f},
                                                 Rect {2.f, 2.f, infinity, 20.f},
                                                 Rect {-infinity, 2.f, 20.f, 20.f}})
                          {
                              g.drawImage(image, bad);
                              g.drawImage(image, bad, good);
                              g.drawImage(image, bad, good, {good, corners});
                              g.drawImage(image, good, good, {bad, corners});
                              g.drawImage(image, good, bad, {good, corners});
                          }

                          g.drawImage(image, {1.0e30f, 2.f, 1.0e30f, 20.f});
                      });

    for (const auto& bad: {AffineTransform {0.f, 0.f, 0.f, 0.f, 0.f, 0.f},
                           AffineTransform {0.1f, 0.2f, 0.3f, 0.6f, 0.f, 0.f},
                           AffineTransform {notANumber, 0.f, 0.f, 1.f, 0.f, 0.f},
                           AffineTransform::rotation(infinity),
                           AffineTransform::translation(infinity, 0.f)})
    {
        for (auto isTurned: {false, true})
        {
            auto scene = LayerScene {good,
                                     [](UI::Graphics& g) { g.fillAll(red); },
                                     [=](UI::Graphics& g, const Layer& drawn)
                                     {
                                         if (isTurned)
                                             turnBy30Degrees(g);

                                         g.drawLayer(drawn);
                                     },
                                     bad};
            check(inkedPixels(rendered(scene)(1.f)) == 0, "a bad layer");
        }
    }
};

auto tPicturesKept = test("CanvasTransform/turnedImagesAndLayersStayInUse") = []
{
    if (!hasDevice())
        return;

    auto cache = ImageCache {};
    auto brief = cache.get(makePlain(blue));
    auto fixture = Fixture {[](UI::Graphics&) {}};
    auto drawn = std::make_unique<Layer>(fixture.content);
    drawn->setBounds({20.f, 5.f, 8.f, 8.f});
    drawn->onPaint = [](UI::Graphics& g) { g.fillAll(red); };

    fixture.content.draw = [&](UI::Graphics& g)
    {
        turnBy30Degrees(g);

        if (brief != nullptr)
            g.drawImage(brief, {8.f, 8.f, 10.f, 10.f});

        if (drawn != nullptr)
            g.drawLayer(*drawn);

        brief.reset();
    };

    auto countOf = [](const Picture& image, const Color& colour)
    {
        return Testing::countPixels(
            image, [&](const Color& c) { return Testing::isNearColor(c, colour); });
    };

    auto image = fixture.render();
    check(countOf(image, blue) > 50, "the image let go");
    check(countOf(image, red) > 30, "the layer");

    fixture.render();
    check(fixture.content.paints == 1);

    drawn->setTransform(AffineTransform::translation(-10.f, 4.f));
    fixture.render();
    check(fixture.content.paints == 2, "a layer that moved paints it again");

    drawn.reset();
    check(countOf(fixture.render(), red) == 0, "a layer that is gone");
};

auto tRefused = test("CanvasTransform/textIsRefusedForNow") = []
{
    if (!hasDevice())
        return;

    auto log = Testing::LogCapture {};
    auto fixture = Fixture {[](UI::Graphics&) {}};

    auto drawAll = [&](UI::Graphics& g)
    {
        g.setColour(Color::black());

        auto advance = g.drawText("text", {4.f, 12.f});
        check(advance > 0.f && advance == g.measureText("text"));
    };

    fixture.content.draw = [&](UI::Graphics& g)
    {
        g.scale(-1.f, 1.f);
        g.translate(-20.f, 0.f);
        drawAll(g);
        drawAll(g);
    };

    check(inkedPixels(fixture.render()) == 0, "nothing under a mirror");
    fixture.content.repaint();
    fixture.render();

    check(log.count("Graphics::drawText under a rotation, scale or shear") == 1,
          "logged once");

    fixture.content.draw = [&](UI::Graphics& g)
    {
        g.scale(2.f, 2.f);
        g.scale(0.5f, 0.5f);
        drawAll(g);
    };
    fixture.content.repaint();
    check(inkedPixels(fixture.render()) > 0, "drawn under a translation");
};

auto tOrdinary = test("CanvasTransform/anOrdinaryComponentIgnoresTheTransform") = []
{
    if (!hasDevice())
        return;

    auto log = Testing::LogCapture {};
    auto plain = [](UI::Graphics& g)
    {
        g.translate(3.f, 2.f);
        paintShapes(g, 2.f);
    };
    auto transformed = [](UI::Graphics& g)
    {
        g.rotate(1.f, {5.f, 5.f});
        g.scale(2.f, 3.f);
        g.addTransform(AffineTransform::translation(3.f, 2.f));
        g.addTransform(AffineTransform::skew(0.3f, 0.f));
        checkBounds("the clip", g.getClipBounds(), {-3.f, -2.f, 40.f, 30.f});
        paintShapes(g, 2.f);
    };

    auto expected = Fixture {plain, false}.render();
    auto actual = Fixture {transformed, false}.render();

    check(Testing::largestDifference(expected, actual) == 0);
    check(log.count("Graphics::addTransform, rotate and scale are only") == 1,
          "logged once");
};
} // namespace CanvasTransformTests
