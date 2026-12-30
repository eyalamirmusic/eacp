#include "CanvasPaintFixture.h"

#include <eacp/TestSupport/LogCapture.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>

using namespace nano;

namespace CanvasBoxShadowTests
{
using namespace eacp;
using namespace eacp::UI;
using CanvasPaintTests::Draw;
using CanvasPaintTests::Fixture;
using CanvasPaintTests::inkedPixels;
using CanvasPaintTests::side;
using TransparencyLayer = UI::Graphics::ScopedTransparencyLayer;
using SavedState = UI::Graphics::ScopedState;
using Picture = eacp::Graphics::Image;

namespace
{
constexpr auto notANumber = std::numeric_limits<float>::quiet_NaN();
constexpr auto infinity = std::numeric_limits<float>::infinity();

const auto yellow = Color {1.f, 1.f, 0.f};
const auto cyan = Color {0.f, 1.f, 1.f};

const auto wholeHost = Rect {0.f, 0.f, side, side};
const auto card = Rect {24.f, 22.f, 32.f, 30.f};
const auto unevenRadii = CornerRadii {2.f, 12.f, 0.f, 7.f};

Picture renderShadowScene(const Draw& draw, float scale = 1.f, bool onCanvas = true)
{
    auto fixture = Fixture {draw, onCanvas};
    fixture.content.setBounds(wholeHost);
    return fixture.render(scale);
}

Draw shadowIn(const Color& colour, const ShadowShape& shadow)
{
    return [=](UI::Graphics& g)
    {
        g.setColour(colour);
        g.drawShadow(shadow);
    };
}

ShadowShape insetOf(ShadowShape shadow)
{
    shadow.inset = true;
    return shadow;
}

// `radii` must fit the box.
bool isInRoundedBox(Point point, const Rect& box, const CornerRadii& radii)
{
    if (point.x < box.x || point.y < box.y || point.x > box.right()
        || point.y > box.bottom())
        return false;

    auto isPastCorner = [&](Point corner, float radius)
    {
        auto x = radius - std::abs(point.x - corner.x);
        auto y = radius - std::abs(point.y - corner.y);
        return x > 0.f && y > 0.f && std::hypot(x, y) > radius;
    };

    return !isPastCorner({box.x, box.y}, radii.topLeft)
           && !isPastCorner({box.right(), box.y}, radii.topRight)
           && !isPastCorner({box.right(), box.bottom()}, radii.bottomRight)
           && !isPastCorner({box.x, box.bottom()}, radii.bottomLeft);
}

struct RoundedArea
{
    bool holds(Point point) const { return isInRoundedBox(point, box, radii); }

    // Of the pixel whose corner is at (x, y), in pixels.
    double coverageAt(int x, int y, float scale) const
    {
        constexpr auto samples = 50;

        auto sample = [&](double across, double down)
        {
            return holds(
                {(float) ((x + across) / scale), (float) ((y + down) / scale)});
        };

        auto corners = (int) sample(0.0, 0.0) + (int) sample(1.0, 0.0)
                       + (int) sample(0.0, 1.0) + (int) sample(1.0, 1.0);

        if (corners == 4)
            return 1.0;

        auto left = (float) x / scale;
        auto top = (float) y / scale;
        auto pixel = 1.f / scale;

        if (left > box.right() || top > box.bottom() || left + pixel < box.x
            || top + pixel < box.y)
            return 0.0;

        auto inside = 0;

        for (auto j = 0; j < samples; ++j)
            for (auto i = 0; i < samples; ++i)
                inside += (int) sample((i + 0.5) / samples, (j + 0.5) / samples);

        return (double) inside / (samples * samples);
    }

    // Its outline passes within a pixel or so of the pixel's centre.
    bool hasEdgeNear(int x, int y, float scale) const
    {
        constexpr auto step = 1.5f;
        auto centre = Point {(float) x + 0.5f, (float) y + 0.5f};
        auto isInside = holds({centre.x / scale, centre.y / scale});

        for (auto j = -1; j <= 1; ++j)
            for (auto i = -1; i <= 1; ++i)
                if (holds({(centre.x + (float) i * step) / scale,
                           (centre.y + (float) j * step) / scale})
                    != isInside)
                    return true;

        return false;
    }

    Rect box;
    CornerRadii radii;
};

RoundedArea casterAreaOf(const ShadowShape& shadow)
{
    auto grow = shadow.inset ? -shadow.spread : shadow.spread;
    auto grown = [&](float radius)
    { return radius > 0.f ? std::max(0.f, radius + grow) : 0.f; };
    const auto& radii = shadow.radii;

    return {{shadow.box.x + shadow.offset.x - grow,
             shadow.box.y + shadow.offset.y - grow,
             shadow.box.w + grow * 2.f,
             shadow.box.h + grow * 2.f},
            {grown(radii.topLeft),
             grown(radii.topRight),
             grown(radii.bottomRight),
             grown(radii.bottomLeft)}};
}

// The shadow's coverage worked out plainly: exact areas, blurred by a Gaussian of
// half the blur radius cut off at that radius, for a square of `size` pixels.
Vector<double> plainCoverage(const ShadowShape& shadow, float scale, int size)
{
    auto reach = (int) std::lround(shadow.blurRadius * scale);
    auto wide = size + reach * 2;
    auto caster = casterAreaOf(shadow);
    auto box = RoundedArea {shadow.box, shadow.radii};

    auto weights = Vector<double> {};
    auto total = 0.0;

    for (auto i = -reach; i <= reach; ++i)
    {
        auto distance = reach > 0 ? (double) i / reach : 0.0;
        weights.add(std::exp(-2.0 * distance * distance));
        total += weights.back();
    }

    auto source = Vector<double> {};
    source.resize(wide * wide, 0.0);

    for (auto y = 0; y < wide; ++y)
        for (auto x = 0; x < wide; ++x)
            source[y * wide + x] = caster.coverageAt(x - reach, y - reach, scale);

    auto across = Vector<double> {};
    across.resize(size * wide, 0.0);

    for (auto y = 0; y < wide; ++y)
        for (auto x = 0; x < size; ++x)
            for (auto i = 0; i < weights.size(); ++i)
                across[y * size + x] +=
                    source[y * wide + x + i] * weights[i] / total;

    auto result = Vector<double> {};
    result.resize(size * size, 0.0);

    for (auto y = 0; y < size; ++y)
    {
        for (auto x = 0; x < size; ++x)
        {
            auto blurred = 0.0;

            for (auto i = 0; i < weights.size(); ++i)
                blurred += across[(y + i) * size + x] * weights[i] / total;

            auto inBox = box.coverageAt(x, y, scale);
            result[y * size + x] =
                shadow.inset ? (1.0 - blurred) * inBox : blurred * (1.0 - inBox);
        }
    }

    return result;
}

// In 8-bit steps.
struct ShadowDifference
{
    int atHardEdges = 0;
    int elsewhere = 0;
    int plainAtHardEdges = 0;
    int plainElsewhere = 0;
};

ShadowDifference differenceOf(const ShadowShape& shadow, float scale, float alpha)
{
    auto draw = shadowIn({0.f, 0.f, 0.f, alpha}, shadow);
    auto recorded = renderShadowScene(draw, scale, false);
    auto onCanvas = renderShadowScene(draw, scale);
    auto size = onCanvas.width();
    auto plain = plainCoverage(shadow, scale, size);
    auto box = RoundedArea {shadow.box, shadow.radii};
    auto caster = casterAreaOf(shadow);
    auto isSharp = shadow.blurRadius * scale < 1.f;
    auto difference = ShadowDifference {};

    auto keepLargest = [](int& largest, double distance)
    { largest = std::max(largest, (int) std::lround(std::abs(distance) * 255.0)); };

    for (auto y = 0; y < size; ++y)
    {
        for (auto x = 0; x < size; ++x)
        {
            auto shown = (double) onCanvas.at(x, y).r;
            auto isHard = box.hasEdgeNear(x, y, scale)
                          || (isSharp && caster.hasEdgeNear(x, y, scale));

            keepLargest(isHard ? difference.atHardEdges : difference.elsewhere,
                        shown - recorded.at(x, y).r);
            keepLargest(isHard ? difference.plainAtHardEdges
                               : difference.plainElsewhere,
                        shown - (1.0 - plain[y * size + x] * alpha));
        }
    }

    check(inkedPixels(onCanvas) > 0, "the shadow draws something");
    return difference;
}

struct Allowed
{
    int atHardEdges = 0;
    int elsewhere = 0;
};

// In 8-bit steps, from a blur worked out plainly. The canvas rounds the blurred
// rows, the columns, the clip and the blend, and flattens curves as CoreGraphics
// does.
constexpr auto plainElsewhere = 5;
constexpr auto plainHardEdges = 16;

// In 8-bit steps, from the normal renderer. It takes an edge pixel by its centre's
// distance, not its area.
constexpr auto exactSquares = Allowed {1, 1};
constexpr auto sharpCurves = Allowed {26, 1};
constexpr auto cornersBetweenPixels = Allowed {53, 1};

// It shades by the distance from the outline: near a Gaussian past a straight side,
// further from one round a curve or where the blur is wider than half the box.
constexpr auto blurredSquares = Allowed {16, 13};
constexpr auto blurredCurves = Allowed {28, 28};
constexpr auto widelyBlurred = Allowed {26, 53};

// The canvas blurs by a whole number of pixels, in as many steps.
constexpr auto fewPixelBlurs = Allowed {22, 24};

void checkShadows(std::string_view name,
                  std::initializer_list<ShadowShape> shadows,
                  const Allowed& allowed,
                  float alpha = 1.f)
{
    for (auto scale: {1.f, 2.f})
    {
        auto largest = ShadowDifference {};

        for (const auto& shadow: shadows)
        {
            auto [atHardEdges, elsewhere, plainAtHardEdges, plainElsewhere] =
                differenceOf(shadow, scale, alpha);
            largest.atHardEdges = std::max(largest.atHardEdges, atHardEdges);
            largest.elsewhere = std::max(largest.elsewhere, elsewhere);
            largest.plainAtHardEdges =
                std::max(largest.plainAtHardEdges, plainAtHardEdges);
            largest.plainElsewhere =
                std::max(largest.plainElsewhere, plainElsewhere);
        }

        auto measured = Strings::concat(name,
                                        " at scale ",
                                        std::to_string((int) scale),
                                        ": hard edges differ by ",
                                        std::to_string(largest.atHardEdges),
                                        ", the rest by ",
                                        std::to_string(largest.elsewhere),
                                        ", from the plain blur by ",
                                        std::to_string(largest.plainAtHardEdges),
                                        " and ",
                                        std::to_string(largest.plainElsewhere));

        check(largest.atHardEdges <= allowed.atHardEdges, measured);
        check(largest.elsewhere <= allowed.elsewhere, measured);
        check(largest.plainAtHardEdges <= plainHardEdges, measured);
        check(largest.plainElsewhere <= plainElsewhere, measured);
    }
}

void checkSame(std::string_view name,
               const Draw& a,
               const Draw& b,
               int tolerance = 0)
{
    for (auto scale: {1.f, 2.f})
    {
        auto first = renderShadowScene(a, scale);
        auto second = renderShadowScene(b, scale);
        auto difference = Testing::largestDifference(first, second);

        check(inkedPixels(first) > 0, "the scene draws something");
        check(difference <= tolerance,
              Strings::concat(name, " differs by ", std::to_string(difference)));
    }
}

Gradient evenGradient(const Color& colour)
{
    return Gradient::linear({0.f, 0.f}, colour, {side, 0.f}, colour);
}
} // namespace

auto tSharp = test("CanvasBoxShadow/withoutBlurItIsTheNormalRenderers") = []
{
    if (!hasDevice())
        return;

    const auto below = Point {5.f, 3.f};

    checkShadows("square",
                 {{card, 0.f, below},
                  {card, 0.f, below, 0.f, 4.f},
                  {card, 0.f, below, 0.f, -4.f}},
                 exactSquares);
    checkShadows("square inset",
                 {insetOf({card, 0.f, below}),
                  insetOf({card, 0.f, below, 0.f, 4.f}),
                  insetOf({card, 0.f, below, 0.f, -2.f})},
                 exactSquares);
    checkShadows("rounded",
                 {{card, 8.f, below},
                  {card, 8.f, below, 0.f, 4.f},
                  {card, 8.f, below, 0.f, -4.f},
                  {card, unevenRadii, below}},
                 sharpCurves);
    checkShadows("rounded inset",
                 {insetOf({card, 8.f, below}),
                  insetOf({card, 8.f, below, 0.f, 4.f}),
                  insetOf({card, unevenRadii, below})},
                 sharpCurves);
    checkShadows("square between pixels",
                 {{card, 0.f, {2.3f, 1.6f}},
                  {card, 0.f, {-4.7f, 3.2f}, 0.f, 1.3f},
                  insetOf({card, 0.f, {2.3f, 1.6f}})},
                 cornersBetweenPixels);
};

auto tBlurred = test("CanvasBoxShadow/blurredItIsNearTheNormalRenderers") = []
{
    if (!hasDevice())
        return;

    const auto below = Point {5.f, 3.f};

    for (auto blur: {2.f, 6.f, 14.f, 24.f})
    {
        auto named = [&](std::string_view kind)
        {
            return Strings::concat(kind, " blurred by ", std::to_string((int) blur));
        };

        auto isWide = blur > card.h / 2.f;
        auto squares = isWide ? widelyBlurred : blurredSquares;
        auto curves = isWide ? widelyBlurred : blurredCurves;

        checkShadows(named("square"),
                     {{card, 0.f, {}, blur}, {card, 0.f, below, blur}},
                     squares);
        checkShadows(named("square spread"),
                     {{card, 0.f, below, blur, 5.f}, {card, 0.f, below, blur, -5.f}},
                     squares);
        checkShadows(named("square between pixels"),
                     {{card, 0.f, {2.3f, 1.6f}, blur}},
                     squares);
        checkShadows(named("rounded"),
                     {{card, 8.f, {}, blur},
                      {card, 8.f, below, blur, 5.f},
                      {card, 8.f, below, blur, -5.f}},
                     curves);
        checkShadows(named("uneven"), {{card, unevenRadii, below, blur}}, curves);
        checkShadows(
            named("square inset"),
            {insetOf({card, 0.f, {}, blur}), insetOf({card, 0.f, below, blur, 3.f})},
            squares);
        checkShadows(named("rounded inset"),
                     {insetOf({card, 8.f, {}, blur}),
                      insetOf({card, 8.f, {2.3f, 1.6f}, blur, 3.f}),
                      insetOf({card, unevenRadii, below, blur})},
                     curves);
        checkShadows(named("translucent"), {{card, 8.f, below, blur}}, curves, 0.4f);
    }

    checkShadows("square blurred by 1", {{card, 0.f, below, 1.f}}, fewPixelBlurs);
    checkShadows("square blurred by 2.5", {{card, 0.f, below, 2.5f}}, fewPixelBlurs);
};

auto tBoxUntouched = test("CanvasBoxShadow/anOuterOneLeavesItsBoxAlone") = []
{
    if (!hasDevice())
        return;

    for (auto radius: {0.f, 9.f})
    {
        for (auto blur: {0.f, 8.f})
        {
            auto draw = [&](UI::Graphics& g)
            {
                g.fillAll(yellow);
                g.setColour(Color::black());
                g.drawShadow({card, radius, {4.f, 4.f}, blur, 3.f});
            };
            auto image = renderShadowScene(draw);
            auto box = RoundedArea {card, CornerRadii::all(radius)};
            auto touched = 0;

            for (auto y = 0; y < image.height(); ++y)
                for (auto x = 0; x < image.width(); ++x)
                    if (box.coverageAt(x, y, 1.f) == 1.0
                        && !Testing::isNearColor(image.at(x, y), yellow, 0.001f))
                        ++touched;

            check(touched == 0);
            check(Testing::isNearColor(image.at(58, 50), yellow) == false);
        }
    }
};

auto tState = test("CanvasBoxShadow/itCastsNothingAndLeavesTheStateAlone") = []
{
    if (!hasDevice())
        return;

    auto drawWith = [](bool isApart, bool hasGradient, bool isInset)
    {
        return [=](UI::Graphics& g)
        {
            g.fillAll(yellow);
            g.reduceClipRegion({10.f, 10.f, 60.f, 55.f});
            g.setBlendMode(UI::BlendMode::multiply);
            g.setColour(cyan);

            if (hasGradient)
                g.setGradient(Gradient::linear({0.f, 0.f}, red, {side, 0.f}, blue));

            g.setShadow({0.f, 0.f, 1.f, 0.7f}, {9.f, 7.f}, 3.f);

            {
                auto shadow = ShadowShape {card, 5.f, {3.f, 3.f}, 6.f, 2.f, isInset};

                if (isApart)
                {
                    auto saved = SavedState {g};
                    g.clearShadow();
                    g.drawShadow(shadow);
                }
                else
                {
                    g.drawShadow(shadow);
                }
            }

            g.fillRect({14.f, 40.f, 60.f, 8.f});
        };
    };

    for (auto hasGradient: {false, true})
        for (auto isInset: {false, true})
            checkSame("the state",
                      drawWith(false, hasGradient, isInset),
                      drawWith(true, hasGradient, isInset));
};

auto tClip = test("CanvasBoxShadow/theClipCutsIt") = []
{
    if (!hasDevice())
        return;

    const auto window = Rect {40.f, 12.f, 25.f, 45.f};
    const auto shadow = ShadowShape {card, 6.f, {4.f, 4.f}, 8.f};
    auto whole = renderShadowScene(shadowIn(Color::black(), shadow));
    auto clipped = renderShadowScene(
        [&](UI::Graphics& g)
        {
            g.reduceClipRegion(window);
            shadowIn(Color::black(), shadow)(g);
        });
    auto wrong = 0;

    for (auto y = 0; y < whole.height(); ++y)
    {
        for (auto x = 0; x < whole.width(); ++x)
        {
            auto isShown =
                isInRoundedBox({(float) x + 0.5f, (float) y + 0.5f}, window, {});
            auto expected = isShown ? whole.at(x, y) : Color::white();
            wrong +=
                Testing::isNearColor(clipped.at(x, y), expected, 0.001f) ? 0 : 1;
        }
    }

    check(wrong == 0);
};

auto tLayer = test("CanvasBoxShadow/aTransparencyLayerFadesIt") = []
{
    if (!hasDevice())
        return;

    for (auto isInset: {false, true})
    {
        auto shadow = ShadowShape {card, 6.f, {4.f, 4.f}, 8.f, 0.f, isInset};
        auto inLayer = [=](UI::Graphics& g)
        {
            auto group = TransparencyLayer {g, 0.5f};
            shadowIn(Color::black(), shadow)(g);
        };

        checkSame("a layer", inLayer, shadowIn({0.f, 0.f, 0.f, 0.5f}, shadow), 2);
    }

    auto castFromOutside = [](float moved)
    {
        return [=](UI::Graphics& g)
        {
            if (moved > 0.f)
                g.setShadow(Color::black(), {-moved, 0.f});

            auto group = TransparencyLayer {g};
            g.setColour(Color::black());
            g.drawShadow({{24.f + moved, 22.f, 32.f, 30.f}, 0.f, {4.f, 4.f}, 6.f});
        };
    };
    checkSame("past the canvas", castFromOutside(100.f), castFromOutside(0.f), 1);
};

auto tBlend = test("CanvasBoxShadow/itLandsInTheBlendMode") = []
{
    if (!hasDevice())
        return;

    const auto shadow = ShadowShape {card, 0.f, {10.f, 0.f}};

    for (auto hasGradient: {false, true})
    {
        for (auto mode: {UI::BlendMode::multiply, UI::BlendMode::copy})
        {
            auto draw = [&](UI::Graphics& g)
            {
                g.fillAll(yellow);
                g.setBlendMode(mode);
                g.setColour(cyan);

                if (hasGradient)
                    g.setGradient(evenGradient(cyan));

                g.drawShadow(shadow);
            };
            auto image = renderShadowScene(draw);
            auto expected = mode == UI::BlendMode::copy ? cyan : green;
            auto wrong = 0;

            for (auto y = 0; y < image.height(); ++y)
            {
                for (auto x = 0; x < image.width(); ++x)
                {
                    auto isShadow = x >= 56 && x < 66 && y >= 22 && y < 52;
                    auto isRight = Testing::isNearColor(
                        image.at(x, y), isShadow ? expected : yellow, 0.005f);
                    wrong += isRight ? 0 : 1;
                }
            }

            check(wrong == 0, std::to_string(wrong));
        }
    }
};

auto tGradient = test("CanvasBoxShadow/aGradientFillsIt") = []
{
    if (!hasDevice())
        return;

    const auto ink = Color {0.8f, 0.2f, 0.1f, 0.7f};

    auto owner = Component {};
    auto slanted = PathShape {owner};
    auto triangle = GPUWidgets::Path {};
    triangle.moveTo({10.f, 14.f});
    triangle.lineTo({72.f, 20.f});
    triangle.lineTo({30.f, 70.f});
    triangle.close();
    slanted.setPath(triangle);

    for (auto isInset: {false, true})
    {
        auto shadow = ShadowShape {card, 7.f, {4.f, 3.f}, 8.f, 2.f, isInset};
        auto drawIn = [&, shadow](bool hasGradient)
        {
            return [&, shadow, hasGradient](UI::Graphics& g)
            {
                g.reduceClipToShape(slanted);
                g.setColour(ink);

                if (hasGradient)
                    g.setGradient(evenGradient(ink));

                g.drawShadow(shadow);
            };
        };
        checkSame("an even gradient", drawIn(true), drawIn(false), 2);
    }

    auto across = Gradient::linear({20.f, 0.f}, red, {60.f, 20.f}, blue);
    auto repeated = across;
    repeated.spread = GradientSpread::Reflect;
    auto radial =
        Gradient::radial({40.f, 40.f}, red, {70.f, 40.f}, {0.f, 0.f, 1.f, 0.3f});

    for (const auto& gradient: {across, repeated, radial})
    {
        auto draw = [&](UI::Graphics& g)
        {
            g.setColour(Color::black());
            g.setGradient(gradient);
            g.drawShadow({card, 0.f, {4.f, 3.f}, 8.f, 2.f});
        };

        for (auto scale: {1.f, 2.f})
        {
            auto recorded = renderShadowScene(draw, scale, false);
            auto onCanvas = renderShadowScene(draw, scale);
            auto difference = Testing::largestDifference(recorded, onCanvas);
            check(difference <= blurredSquares.elsewhere,
                  Strings::concat("a gradient differs by ",
                                  std::to_string(difference)));
        }
    }
};

auto tBadInput = test("CanvasBoxShadow/badInputDrawsNothing") = []
{
    if (!hasDevice())
        return;

    auto shadows = Vector<ShadowShape> {{Rect {}, 4.f, {}, 5.f, 5.f},
                                        {{20.f, 20.f, 0.f, 20.f}, 0.f, {}, 5.f, 5.f},
                                        {{20.f, 20.f, -9.f, 20.f}, 0.f, {}, 5.f},
                                        {card, 4.f, {9.f, 9.f}, 5.f, -15.f},
                                        {card, 4.f, {9.f, 9.f}, 5.f, -400.f}};

    for (auto bad: {notANumber, infinity, -infinity})
    {
        shadows.add({{bad, 20.f, 20.f, 20.f}, 4.f, {9.f, 9.f}});
        shadows.add({{20.f, 20.f, 20.f, bad}, 4.f, {9.f, 9.f}});
        shadows.add({card, bad, {9.f, 9.f}});
        shadows.add({card, 4.f, {bad, 9.f}});
        shadows.add({card, 4.f, {9.f, 9.f}, bad});
        shadows.add({card, 4.f, {9.f, 9.f}, 5.f, bad});
    }

    for (const auto& shadow: shadows)
    {
        check(inkedPixels(renderShadowScene(shadowIn(Color::black(), shadow))) == 0);

        if (!(shadow.spread < 0.f))
            check(inkedPixels(
                      renderShadowScene(shadowIn(Color::black(), insetOf(shadow))))
                  == 0);
    }

    check(inkedPixels(renderShadowScene(
              shadowIn(Color::transparent(), {card, 4.f, {9.f, 9.f}})))
          == 0);

    checkSame("a negative blur",
              shadowIn(Color::black(), {card, 4.f, {5.f, 5.f}, -8.f}),
              shadowIn(Color::black(), {card, 4.f, {5.f, 5.f}}));
    checkSame("negative radii",
              shadowIn(Color::black(), {card, -4.f, {5.f, 5.f}}),
              shadowIn(Color::black(), {card, 0.f, {5.f, 5.f}}));
    checkSame("an inset spread past the middle",
              shadowIn(Color::black(), insetOf({card, 4.f, {}, 3.f, 50.f})),
              [](UI::Graphics& g)
              {
                  g.setColour(Color::black());
                  g.fillRoundedRect(card, 4.f);
              });
};

auto tHuge = test("CanvasBoxShadow/hugeValuesDoNotThrow") = []
{
    if (!hasDevice())
        return;

    auto log = Testing::LogCapture {};
    auto huge = Vector<ShadowShape> {};

    for (auto value: {7.e3f, 3.e5f, 1.e9f, 3.e38f})
    {
        huge.add({card, 4.f, {}, value});
        huge.add({card, 4.f, {value, 0.f}, 4.f});
        huge.add({card, 4.f, {0.f, -value}, 4.f});
        huge.add({card, 4.f, {}, value, value});
        huge.add({card, value, {4.f, 4.f}, 4.f});
        huge.add({{-value, -value, value, value}, value, {4.f, 4.f}, 4.f});
    }

    auto fixture = Fixture {[](UI::Graphics&) {}};
    fixture.content.setBounds(wholeHost);
    fixture.content.draw = [&](UI::Graphics& g)
    {
        g.setColour(Color::black());

        for (const auto& shadow: huge)
        {
            g.drawShadow(shadow);
            g.drawShadow(insetOf(shadow));
        }
    };
    fixture.render();
    fixture.content.repaint();
    fixture.render();
    check(log.count("Graphics::drawShadow with an offset") == 1);

    auto isDark = [](const Picture& image, int x, int y)
    { return Testing::isNearColor(image.at(x, y), Color::black()); };

    for (auto spread: {9999.f, 1.e6f})
    {
        auto image = renderShadowScene(
            shadowIn(Color::black(), {card, 4.f, {}, 4.f, spread}));
        check(isDark(image, 0, 0) && isDark(image, 79, 79) && isDark(image, 22, 40));
        check(Testing::isNearColor(image.at(40, 40), Color::white()));
    }

    auto wideShadow = [](float reach)
    {
        return shadowIn(Color::black(),
                        {{-reach, 20.f, reach * 2.f, 20.f}, 6.f, {0.f, 6.f}, 5.f});
    };
    checkSame("a wide box", wideShadow(1.e6f), wideShadow(200.f));

    auto deepInset = [](float reach)
    {
        return shadowIn(
            Color::black(),
            insetOf({{-reach, 20.f, reach * 2.f, 20.f}, 6.f, {0.f, 6.f}, 5.f}));
    };
    checkSame("a wide inset", deepInset(1.e6f), deepInset(200.f));
};

auto tRepaint = test("CanvasBoxShadow/twoPaintsAreIdentical") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {[](UI::Graphics& g)
                            {
                                g.setColour({0.f, 0.f, 0.f, 0.6f});
                                g.drawShadow({card, 6.f, {2.5f, 3.f}, 9.f, 2.f});
                                g.setGradient(evenGradient(red));
                                g.drawShadow(insetOf({card, 6.f, {}, 5.f}));
                            }};
    fixture.content.setBounds(wholeHost);

    auto first = fixture.render();
    fixture.content.repaint();
    auto second = fixture.render();

    check(fixture.content.paints == 2);
    check(inkedPixels(first) > 0);
    check(Testing::largestDifference(first, second) == 0);
};
} // namespace CanvasBoxShadowTests
