#include "CanvasPaintFixture.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/TestSupport/LogCapture.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <string>

using namespace nano;

namespace CanvasShadowStateTests
{
using namespace eacp;
using namespace eacp::UI;
using CanvasPaintTests::Draw;
using CanvasPaintTests::Fixture;
using CanvasPaintTests::inkedPixels;
using TransparencyLayer = UI::Graphics::ScopedTransparencyLayer;
using SavedState = UI::Graphics::ScopedState;

namespace
{
constexpr auto notANumber = std::numeric_limits<float>::quiet_NaN();
constexpr auto infinity = std::numeric_limits<float>::infinity();

const auto yellow = Color {1.f, 1.f, 0.f};
const auto cyan = Color {0.f, 1.f, 1.f};
const auto magenta = Color {1.f, 0.f, 1.f};

// In 8-bit steps: a dithered gradient, and the rounding of a layer's bytes.
constexpr auto byteTolerance = 1;

// What the component shows at one of its points.
using ColourAt = std::function<Color(Point)>;

bool isInside(const Rect& box, Point point)
{
    return point.x >= box.x && point.x < box.right() && point.y >= box.y
           && point.y < box.y + box.h;
}

int blackPixels(const eacp::Graphics::Image& image)
{
    return Testing::countPixels(image, Testing::isBlack);
}

void fillBox(UI::Graphics& g, const Rect& box, const Color& colour)
{
    g.setColour(colour);
    g.fillRect(box);
}

Gradient plainGradient(const Color& colour)
{
    return Gradient::linear({0.f, 0.f}, colour, {40.f, 0.f}, colour);
}

void fillGradientBox(UI::Graphics& g, const Rect& box, const Color& colour)
{
    g.setGradient(plainGradient(colour));
    g.fillRect(box);
    g.clearGradient();
}

void checkEveryPixel(std::string_view name,
                     const Draw& draw,
                     const ColourAt& colourAt,
                     int tolerance = 0)
{
    for (auto scale: {1.f, 2.f})
    {
        auto image = Fixture {draw}.render(scale);
        auto wrong = 0;

        for (auto y = 0; y < (int) (30.f * scale); ++y)
        {
            for (auto x = 0; x < (int) (40.f * scale); ++x)
            {
                auto pixel =
                    image.at((int) (10.f * scale) + x, (int) (20.f * scale) + y);
                auto expected = colourAt(
                    {((float) x + 0.5f) / scale, ((float) y + 0.5f) / scale});
                auto isRight = Testing::isNearRgb8(pixel,
                                                   (int) (expected.r * 255.f),
                                                   (int) (expected.g * 255.f),
                                                   (int) (expected.b * 255.f),
                                                   tolerance);
                wrong += isRight ? 0 : 1;
            }
        }

        check(wrong == 0,
              Strings::concat(name,
                              " at a scale of ",
                              std::to_string((int) scale),
                              " has wrong pixels: ",
                              std::to_string(wrong)));
    }
}

ColourAt boxOverShadow(const Rect& box, const Color& colour, const Rect& shadow)
{
    return [=](Point point)
    {
        if (isInside(box, point))
            return colour;

        return isInside(shadow, point) ? Color::black() : Color::white();
    };
}

// The call in a shadow against a transparency layer of it in that shadow.
void checkCastsOne(std::string_view name, Fixture& fixture)
{
    const auto draw = fixture.content.draw;

    auto renderWith = [&](const Draw& drawWith, float scale)
    {
        fixture.content.draw = drawWith;
        fixture.content.repaint();
        return fixture.render(scale);
    };

    for (auto blur: {0.f, 2.f})
    {
        auto direct = [&](UI::Graphics& g)
        {
            g.setShadow({0.f, 0.f, 0.4f}, {3.f, 2.f}, blur);
            draw(g);
        };
        auto grouped = [&](UI::Graphics& g)
        {
            g.setShadow({0.f, 0.f, 0.4f}, {3.f, 2.f}, blur);
            auto group = TransparencyLayer {g};
            draw(g);
        };

        for (auto scale: {1.f, 2.f})
        {
            auto image = renderWith(direct, scale);
            auto difference =
                Testing::largestDifference(image, renderWith(grouped, scale));
            auto shadow = Testing::largestDifference(image, renderWith(draw, scale));

            check(shadow > 100, Strings::concat(name, " casts a shadow"));
            check(difference <= byteTolerance,
                  Strings::concat(name,
                                  " is not one shadow, off by ",
                                  std::to_string(difference)));
        }
    }

    fixture.content.draw = draw;
}

void checkCastsOne(std::string_view name, const Draw& draw)
{
    auto fixture = Fixture {draw};
    checkCastsOne(name, fixture);
}

ImageRef makePicture(ImageCache& cache)
{
    auto picture = eacp::Graphics::Image {8, 8};

    for (auto y = 0; y < 8; ++y)
        for (auto x = 0; x < 8; ++x)
            picture.set(x, y, {(float) x / 7.f, (float) y / 7.f, 0.5f, 1.f});

    return cache.get(picture);
}
} // namespace

auto tHard = test("CanvasShadowState/aHardShadowLandsAtItsOffset") = []
{
    if (!hasDevice())
        return;

    const auto box = Rect {12.f, 10.f, 10.f, 8.f};

    for (auto offset: {Point {14.f, 9.f}, Point {4.f, -3.f}, Point {-5.f, 6.f}})
    {
        auto draw = [&](UI::Graphics& g)
        {
            g.translate(2.f, 1.f);
            g.setShadow(Color::black(), offset);
            fillBox(g, {box.x - 2.f, box.y - 1.f, box.w, box.h}, red);
        };
        auto shadow = Rect {box.x + offset.x, box.y + offset.y, box.w, box.h};
        checkEveryPixel("a box", draw, boxOverShadow(box, red, shadow));
    }
};

auto tBlurred = test("CanvasShadowState/aBlurredShadowIsTheCanvassOwn") = []
{
    if (!hasDevice())
        return;

    auto draw = [](UI::Graphics& g)
    {
        g.setShadow({0.f, 0.2f, 1.f, 0.8f}, {6.f, 4.f}, 5.f);
        fillBox(g, {8.f, 6.f, 14.f, 10.f}, red);
    };

    for (auto scale: {1, 2})
    {
        auto canvas = CanvasGPU::ComputeColorCanvas {
            40 * scale, 30 * scale, CanvasGPU::Backend::device};
        canvas.setShadow(
            {6.0 * scale, -4.0 * scale}, 5.0 * scale, 0.0, 0.2f, 1.0, 0.8f);
        canvas.setFillColor(1.0, 0.0, 0.0);
        canvas.fillRect({8.0 * scale, 14.0 * scale, 14.0 * scale, 10.0 * scale});

        auto expected = canvas.getBitmap();
        auto image = Fixture {draw}.render((float) scale);
        auto wrong = 0;
        auto partial = 0;

        for (auto y = 0; y < expected.height; ++y)
        {
            for (auto x = 0; x < expected.width; ++x)
            {
                auto pixel = expected.at(x, y);
                auto overWhite = [&](int channel)
                { return channel + 255 - pixel.a; };
                auto isRight =
                    Testing::isNearRgb8(image.at(10 * scale + x, 20 * scale + y),
                                        overWhite(pixel.r),
                                        overWhite(pixel.g),
                                        overWhite(pixel.b),
                                        byteTolerance);
                wrong += isRight ? 0 : 1;
                partial += pixel.a > 0 && pixel.a < 200 ? 1 : 0;
            }
        }

        check(wrong == 0, Strings::concat("wrong pixels: ", std::to_string(wrong)));
        check(partial > 100 * scale * scale, "the blur shows");
    }
};

auto tState = test("CanvasShadowState/itFollowsTheStateStack") = []
{
    if (!hasDevice())
        return;

    auto draw = [](UI::Graphics& g)
    {
        const auto below = Point {0.f, 5.f};
        fillBox(g, {0.f, 0.f, 5.f, 5.f}, red);

        {
            auto saved = SavedState {g};
            g.setShadow(Color::black(), below);
            fillBox(g, {5.f, 0.f, 5.f, 5.f}, red);

            {
                auto inner = SavedState {g};
                g.clearShadow();
                fillBox(g, {10.f, 0.f, 5.f, 5.f}, red);
            }

            fillBox(g, {15.f, 0.f, 5.f, 5.f}, red);
            g.setShadow(Color::black(), {0.f, 10.f});
            fillBox(g, {20.f, 0.f, 5.f, 5.f}, red);
        }

        fillBox(g, {25.f, 0.f, 5.f, 5.f}, red);
        g.setShadow(Color::black(), below);
        g.clearShadow();
        fillBox(g, {30.f, 0.f, 5.f, 5.f}, red);
    };

    auto expected = [](Point point)
    {
        if (point.y < 5.f && point.x < 35.f)
            return red;

        auto isShadow = isInside({5.f, 5.f, 5.f, 5.f}, point)
                        || isInside({15.f, 5.f, 5.f, 5.f}, point)
                        || isInside({20.f, 10.f, 5.f, 5.f}, point);

        return isShadow ? Color::black() : Color::white();
    };
    checkEveryPixel("the stack", draw, expected);
};

auto tGroupShadow = test("CanvasShadowState/aTransparencyLayerCastsOne") = []
{
    if (!hasDevice())
        return;

    auto draw = [](UI::Graphics& g)
    {
        g.setShadow(Color::black(), {4.f, 0.f});

        {
            auto group = TransparencyLayer {g};
            fillBox(g, {8.f, 2.f, 10.f, 10.f}, blue);
            fillBox(g, {2.f, 2.f, 10.f, 10.f}, red);
            g.setShadow(Color::black(), {0.f, 20.f});
        }

        fillBox(g, {2.f, 15.f, 10.f, 5.f}, green);
    };
    auto expected = [](Point point)
    {
        if (isInside({2.f, 2.f, 10.f, 10.f}, point))
            return red;

        if (isInside({12.f, 2.f, 6.f, 10.f}, point))
            return blue;

        if (isInside({2.f, 15.f, 10.f, 5.f}, point))
            return green;

        auto isShadow = isInside({18.f, 2.f, 4.f, 10.f}, point)
                        || isInside({12.f, 15.f, 4.f, 5.f}, point);

        return isShadow ? Color::black() : Color::white();
    };
    checkEveryPixel("a layer", draw, expected);

    auto inside = [](UI::Graphics& g)
    {
        auto group = TransparencyLayer {g};
        g.setShadow(Color::black(), {5.f, 0.f});
        fillBox(g, {2.f, 2.f, 10.f, 10.f}, red);
    };
    checkEveryPixel(
        "one set inside",
        inside,
        boxOverShadow({2.f, 2.f, 10.f, 10.f}, red, {7.f, 2.f, 10.f, 10.f}));

    auto bounded = [](UI::Graphics& g)
    {
        g.reduceClipRegion({0.f, 0.f, 16.f, 30.f});
        g.translate(1.f, 1.f);
        g.setShadow(Color::black(), {6.f, 3.f});
        auto group = TransparencyLayer {g, {1.f, 1.f, 10.f, 10.f}};
        check(isNear(g.getClipBounds().w, 10.f));
        fillBox(g, {-50.f, -50.f, 200.f, 200.f}, red);
    };
    checkEveryPixel(
        "bounds",
        bounded,
        boxOverShadow({2.f, 2.f, 10.f, 10.f}, red, {8.f, 5.f, 8.f, 10.f}));

    auto nothing = [](UI::Graphics& g)
    {
        g.setShadow(Color::black(), {6.f, 3.f});

        for (auto bounds: {Rect {}, Rect {notANumber, 0.f, 5.f, 5.f}})
        {
            auto group = TransparencyLayer {g, bounds};
            fillBox(g, {0.f, 0.f, 40.f, 30.f}, red);
        }

        auto group = TransparencyLayer {g, {0.f, 0.f, 9.f, 9.f}, notANumber};
        g.fillAll(red);
    };
    check(inkedPixels(Fixture {nothing}.render()) == 0);
};

auto tOneEach = test("CanvasShadowState/everyCallCastsOne") = []
{
    if (!hasDevice())
        return;

    const auto box = Rect {4.f, 4.f, 24.f, 18.f};
    auto withGradient = [&](const Gradient& gradient)
    {
        return [&, gradient](UI::Graphics& g)
        {
            g.setGradient(gradient);
            g.fillRoundedRect(box, 6.f);
        };
    };
    auto spread = [](Gradient gradient, GradientSpread how)
    {
        gradient.spread = how;
        return gradient;
    };
    const auto across = Gradient::linear({4.f, 0.f}, yellow, {12.f, 4.f}, red);

    checkCastsOne("a rect", [&](UI::Graphics& g) { fillBox(g, box, red); });
    checkCastsOne("a rounded rect",
                  [&](UI::Graphics& g)
                  {
                      g.setColour(red);
                      g.fillRoundedRect(box, 7.f);
                  });
    checkCastsOne("a line",
                  [&](UI::Graphics& g)
                  {
                      g.setColour(red);
                      g.drawLine({4.f, 4.f}, {30.f, 20.f}, 3.f);
                  });
    checkCastsOne("a border",
                  [&](UI::Graphics& g)
                  {
                      g.setColour(red);
                      g.drawRoundedRect(box, 6.f, 3.f);
                  });
    checkCastsOne("a border whose hole passes its corner",
                  [&](UI::Graphics& g)
                  {
                      g.setColour(red);
                      g.drawRoundedRect(box,
                                        CornerRadii::all(9.f),
                                        BorderWidths {1.f, 1.f, 1.f, 11.f});
                  });
    checkCastsOne("a gradient", withGradient(across));
    checkCastsOne("a repeated gradient",
                  withGradient(spread(across, GradientSpread::Repeat)));
    checkCastsOne("a gradient border",
                  [&](UI::Graphics& g)
                  {
                      g.setGradient(across);
                      g.drawRoundedRect(box,
                                        CornerRadii::all(9.f),
                                        BorderWidths {1.f, 1.f, 1.f, 11.f});
                  });
    checkCastsOne("text",
                  [](UI::Graphics& g)
                  {
                      g.setColour(red);
                      g.setFontSize(16.f);
                      g.setLetterSpacing(-5.f);
                      g.drawText("WAWAW", Point {4.f, 20.f});
                  });
    checkCastsOne("text and emoji",
                  [](UI::Graphics& g)
                  {
                      g.setColour(yellow);
                      g.setFontSize(16.f);
                      g.setLetterSpacing(-7.f);
                      g.drawText("W\xF0\x9F\x98\x80W\xF0\x9F\x98\x80",
                                 Point {4.f, 20.f});
                  });

    auto cache = ImageCache {};
    auto image = makePicture(cache);
    const auto whole = Rect {0.f, 0.f, 8.f, 8.f};
    checkCastsOne("an image", [&](UI::Graphics& g) { g.drawImage(image, box); });
    checkCastsOne(
        "a rounded image",
        [&](UI::Graphics& g)
        {
            g.drawImage(image, whole, box, RoundedRect {box, CornerRadii::all(8.f)});
        });

    auto layers = Fixture {[](UI::Graphics&) {}};
    auto layer = Layer {layers.content};
    layer.setBounds(box);
    layer.onPaint = [](UI::Graphics& g) { g.fillAll(blue); };
    layers.content.draw = [&](UI::Graphics& g) { g.drawLayer(layer); };
    checkCastsOne("a layer", layers);

    auto paths = Fixture {[](UI::Graphics&) {}};
    auto path = PathShape {paths.content};
    auto triangle = GPUWidgets::Path {};
    triangle.moveTo({4.f, 4.f});
    triangle.lineTo({30.f, 8.f});
    triangle.lineTo({10.f, 24.f});
    triangle.close();
    path.setPath(triangle);
    paths.content.draw = [&](UI::Graphics& g)
    {
        g.setColour(red);
        g.fillPath(path);
    };
    checkCastsOne("a path", paths);
};

auto tBorderShadow = test("CanvasShadowState/aBordersShadowShowsInItsHole") = []
{
    if (!hasDevice())
        return;

    const auto box = Rect {4.f, 4.f, 20.f, 16.f};
    auto isOnBorder = [&](Point point)
    {
        auto hole = Rect {box.x + 2.f, box.y + 2.f, box.w - 4.f, box.h - 4.f};
        return isInside(box, point) && !isInside(hole, point);
    };
    auto draw = [&](UI::Graphics& g)
    {
        g.setShadow(Color::black(), {5.f, 3.f});
        g.setColour(red);
        g.drawRect(box, 2.f);
    };
    auto expected = [&](Point point)
    {
        if (isOnBorder(point))
            return red;

        return isOnBorder({point.x - 5.f, point.y - 3.f}) ? Color::black()
                                                          : Color::white();
    };
    checkEveryPixel("a border", draw, expected);
};

auto tClips = test("CanvasShadowState/theClipCutsTheShadowAndNotItsCaster") = []
{
    if (!hasDevice())
        return;

    auto cache = ImageCache {};
    auto image = makePicture(cache);

    struct Case
    {
        std::string_view name;
        std::function<void(UI::Graphics&, const Rect&)> draw;
    };

    auto cases = Vector<Case> {
        {"a rect", [](UI::Graphics& g, const Rect& box) { fillBox(g, box, red); }},
        {"a gradient",
         [](UI::Graphics& g, const Rect& box) { fillGradientBox(g, box, red); }},
        {"an image",
         [&](UI::Graphics& g, const Rect& box) { g.drawImage(image, box); }},
        {"a layer",
         [](UI::Graphics& g, const Rect& box)
         {
             auto group = TransparencyLayer {g};
             fillBox(g, box, red);
         }},
        {"a gradient in a layer",
         [](UI::Graphics& g, const Rect& box)
         {
             auto group = TransparencyLayer {g};
             fillGradientBox(g, box, red);
         }},
        {"a layer with bounds",
         [](UI::Graphics& g, const Rect& box)
         {
             auto group = TransparencyLayer {g, box};
             fillBox(g, {-90.f, -90.f, 300.f, 300.f}, red);
         }}};

    for (const auto& [name, drawBox]: cases)
    {
        auto pastTheClip = [&](UI::Graphics& g)
        {
            g.reduceClipRegion({0.f, 0.f, 14.f, 30.f});
            g.setShadow(Color::black(), {-6.f, 0.f});
            drawBox(g, {16.f, 2.f, 10.f, 10.f});
        };
        auto inClip = boxOverShadow({}, red, {10.f, 2.f, 4.f, 10.f});
        checkEveryPixel(name, pastTheClip, inClip);

        auto pastTheCanvas = [&](UI::Graphics& g)
        {
            g.setShadow(Color::black(), {-6.f, 0.f});
            drawBox(g, {42.f, 2.f, 10.f, 10.f});
        };
        auto onCanvas = boxOverShadow({}, red, {36.f, 2.f, 4.f, 10.f});
        checkEveryPixel(name, pastTheCanvas, onCanvas);
    }

    auto textAt = [](float x, bool isShadowOnly)
    {
        return [=](UI::Graphics& g)
        {
            g.setFontSize(16.f);
            g.setColour(Color::black());

            if (isShadowOnly)
                g.setShadow(Color::black(), {-60.f, 0.f});

            g.drawText("Ag", Point {x, 20.f});
        };
    };
    auto text = Fixture {textAt(8.f, false)}.render();
    auto shadow = Fixture {textAt(68.f, true)}.render();
    check(inkedPixels(text) > 20);
    check(Testing::largestDifference(text, shadow) <= byteTolerance,
          "text past the canvas");
};

auto tBlend = test("CanvasShadowState/itLandsInTheBlendMode") = []
{
    if (!hasDevice())
        return;

    using FillBox = void (*)(UI::Graphics&, const Rect&, const Color&);

    for (auto fill: {(FillBox) fillBox, (FillBox) fillGradientBox})
    {
        auto drawIn = [&](UI::BlendMode mode)
        {
            return [=](UI::Graphics& g)
            {
                g.fillAll(yellow);
                g.setBlendMode(mode);
                g.setShadow(cyan, {15.f, 0.f});
                fill(g, {5.f, 5.f, 10.f, 10.f}, magenta);
            };
        };
        auto expected = [](const Color& box, const Color& shadow)
        {
            return [=](Point point)
            {
                if (isInside({5.f, 5.f, 10.f, 10.f}, point))
                    return box;

                return isInside({20.f, 5.f, 10.f, 10.f}, point) ? shadow : yellow;
            };
        };

        checkEveryPixel("multiply",
                        drawIn(UI::BlendMode::multiply),
                        expected(red, green),
                        byteTolerance);

        auto isGrouped = fill == (FillBox) fillGradientBox;
        checkEveryPixel("copy",
                        drawIn(UI::BlendMode::copy),
                        expected(magenta, isGrouped ? yellow : cyan),
                        byteTolerance);
    }
};

auto tBadInput = test("CanvasShadowState/badInputCastsNone") = []
{
    if (!hasDevice())
        return;

    struct Case
    {
        std::string_view name;
        Color colour = Color::black();
        Point offset {8.f, 6.f};
        float blur = 0.f;
    };

    auto drawWith = [](const Case& shadow)
    {
        return [=](UI::Graphics& g)
        {
            g.setShadow(Color::black(), {3.f, 3.f});
            g.setShadow(shadow.colour, shadow.offset, shadow.blur);
            fillBox(g, {5.f, 5.f, 10.f, 10.f}, red);
        };
    };

    for (const auto& shadow: Vector<Case> {
             {.name = "transparent", .colour = {0.f, 0.f, 0.f, 0.f}},
             {.name = "a NaN alpha", .colour = {0.f, 0.f, 0.f, notANumber}},
             {.name = "a NaN offset", .offset = {notANumber, 1.f}},
             {.name = "an infinite offset", .offset = {1.f, -infinity}},
             {.name = "a NaN blur", .blur = notANumber},
             {.name = "an infinite blur", .blur = infinity}})
        checkEveryPixel(shadow.name,
                        drawWith(shadow),
                        boxOverShadow({5.f, 5.f, 10.f, 10.f}, red, {}));

    checkEveryPixel(
        "a negative blur",
        drawWith({.name = "", .blur = -7.f}),
        boxOverShadow({5.f, 5.f, 10.f, 10.f}, red, {13.f, 11.f, 10.f, 10.f}));
};

auto tHuge = test("CanvasShadowState/hugeShapesAndShadowsDraw") = []
{
    if (!hasDevice())
        return;

    const auto huge = Rect {-1.0e6f, -1.0e6f, 2.0e6f, 2.0e6f};

    for (auto blur: {0.f, 3.f, 500.f})
    {
        auto draw = [&](UI::Graphics& g)
        {
            g.setShadow(Color::black(), {4.f, 5.f}, blur);
            g.setColour(red);
            g.fillRect(huge);
            g.fillRoundedRect(huge, 50.f);
            g.drawLine({-1.0e6f, 10.f}, {1.0e6f, 10.f}, 4.f);
            g.drawRect(huge, 5.f);
            fillGradientBox(g, huge, red);
            auto group = TransparencyLayer {g, huge};
            fillBox(g, huge, red);
        };
        checkEveryPixel("a huge shape",
                        draw,
                        boxOverShadow({0.f, 0.f, 40.f, 30.f}, red, {}),
                        byteTolerance);
    }

    auto fromAfar = [](UI::Graphics& g)
    {
        g.setShadow(Color::black(), {1.0e5f, 0.f});
        fillBox(g, {-99995.f, 5.f, 10.f, 8.f}, red);
    };

    // CoreGraphics covers 254/255 of the first column of a rect left of 0.
    checkEveryPixel("a far shape",
                    fromAfar,
                    boxOverShadow({}, red, {5.f, 5.f, 10.f, 8.f}),
                    byteTolerance);
};

auto tTooFar = test("CanvasShadowState/oneTooFarToCastIsLoggedOnce") = []
{
    if (!hasDevice())
        return;

    auto log = Testing::LogCapture {};
    auto reports = [&] { return log.count("Graphics::setShadow with an offset"); };

    auto tooFar = Fixture {[](UI::Graphics& g)
                           {
                               g.setShadow(Color::black(), {6.0e5f, 0.f});
                               fillBox(g, {0.f, 0.f, 10.f, 10.f}, red);
                               g.setShadow(Color::black(), {0.f, 3.0e38f});
                               fillGradientBox(g, {10.f, 0.f, 10.f, 10.f}, red);
                               auto group = TransparencyLayer {g};
                               fillBox(g, {20.f, 0.f, 10.f, 10.f}, red);
                           }};

    for (auto scale: {1.f, 2.f})
    {
        auto image = tooFar.render(scale);
        check(inkedPixels(image) == (int) (300.f * scale * scale));
        check(blackPixels(image) == 0);
    }

    check(reports() == 1);

    auto nested = Fixture {[](UI::Graphics& g)
                           {
                               g.setShadow(Color::black(), {2.0e5f, 0.f});
                               auto outer = TransparencyLayer {g};
                               g.setShadow(Color::black(), {2.0e5f, 0.f});
                               auto inner = TransparencyLayer {g};
                               fillBox(g, {0.f, 0.f, 10.f, 10.f}, red);
                           }};
    check(inkedPixels(nested.render()) == 100);
    check(reports() == 2, "each reaches farther");
};

auto tShadowRepeated = test("CanvasShadowState/everyPaintStartsWithNone") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {[](UI::Graphics& g)
                            {
                                fillBox(g, {0.f, 0.f, 10.f, 10.f}, green);
                                g.setBlendMode(UI::BlendMode::multiply);
                                g.setShadow(Color::black(), {12.f, 9.f}, 3.f);
                                g.setColour(red);
                                g.drawText("Ag\xF0\x9F\x98\x80", Point {4.f, 18.f});
                                g.beginTransparencyLayer(0.5f);
                                g.setShadow(Color::black(), {2.f, 2.f});
                                fillGradientBox(g, {5.f, 5.f, 10.f, 10.f}, blue);
                            }};

    auto first = fixture.render();
    fixture.content.repaint();
    auto second = fixture.render();
    check(fixture.content.paints == 2);
    check(Testing::largestDifference(first, second) == 0);

    fixture.content.draw = [](UI::Graphics& g)
    { fillBox(g, {5.f, 5.f, 10.f, 10.f}, green); };
    fixture.content.repaint();
    auto third = fixture.render();
    check(inkedPixels(third) == 100);
    check(Testing::countPixels(third, Testing::isGreen) == 100);

    auto tooLarge = Fixture {[](UI::Graphics& g)
                             {
                                 g.setShadow(Color::black(), {2.f, 2.f});
                                 auto group =
                                     TransparencyLayer {g, {0.f, 0.f, 9.f, 9.f}};
                                 g.fillAll(red);
                             }};
    tooLarge.content.setBounds({0.f, 0.f, 5000.f, 10.f});
    check(inkedPixels(tooLarge.render()) == 0, "with no canvas to draw on");
};

auto tNotOnCanvas = test("CanvasShadowState/anOrdinaryComponentCastsNone") = []
{
    if (!hasDevice())
        return;

    auto log = Testing::LogCapture {};
    auto reports = [&] { return log.count("Graphics::setShadow is only"); };

    auto drawWith = [](bool isShadowed)
    {
        return [=](UI::Graphics& g)
        {
            if (isShadowed)
                g.setShadow(Color::black(), {5.f, 5.f}, 2.f);

            fillBox(g, {5.f, 5.f, 10.f, 10.f}, red);
            g.drawText("Ag", Point {4.f, 28.f});

            if (isShadowed)
                g.clearShadow();
        };
    };

    auto plain = Fixture {drawWith(false), false}.render();
    check(reports() == 0);

    auto shadowed = Fixture {drawWith(true), false};
    check(Testing::largestDifference(plain, shadowed.render()) == 0);
    shadowed.content.repaint();
    shadowed.render();
    check(reports() == 1);

    auto recorder = Recorder {};
    recorder.g.fillRect({0.f, 0.f, 5.f, 5.f});
    recorder.g.setShadow(Color::black(), {5.f, 5.f});
    recorder.g.fillRect({0.f, 0.f, 5.f, 5.f});
    check(recorder.list.getClips().empty(), "no clip to break the batch");
};
} // namespace CanvasShadowStateTests
