#include "CanvasPaintFixture.h"

#include <eacp/TestSupport/LogCapture.h>

#include <algorithm>
#include <cmath>
#include <string>

using namespace nano;

namespace CanvasTextTests
{
using namespace CanvasPaintTests;

namespace
{
const auto textBounds = Rect {10.f, 20.f, 60.f, 44.f};
const auto alphabet =
    std::string {"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"};

// For several translucent fills or glyph edges over each other, each of which can
// add to the rounding of those below.
constexpr auto pileTolerance = 3;

const auto grinning = std::string {"\xF0\x9F\x98\x80"};
const auto sunglasses = std::string {"\xF0\x9F\x98\x8E"};

Font fontOf(float points)
{
    return {.pointSize = points};
}

// Text's FontPresence test fails without one where EACP_REQUIRE_FONTS is set.
bool hasColourGlyphs()
{
    auto layout = Vector<Text::PlacedGlyph> {};
    auto renderer = Text::TextRenderer {16.f};
    renderer.layoutInto(layout, grinning + sunglasses, {}, fontOf(16.f));

    auto isColoured = [](const Text::PlacedGlyph& glyph) { return glyph.colored; };
    auto found =
        layout.size() == 2 && std::all_of(layout.begin(), layout.end(), isColoured);

    if (!found)
        LOG("[skipped] no colour emoji face on this machine");

    return found;
}

using ToleranceOf = std::function<int(Text::GlyphEngine, float scale)>;

void checkSameText(const Draw& draw,
                   const ToleranceOf& toleranceOf,
                   const Rect& bounds = textBounds)
{
    for (auto engine: {Text::GlyphEngine::Platform, Text::GlyphEngine::Canvas})
    {
        for (auto scale: {1.f, 2.f})
        {
            auto difference = routeDifference(draw, scale, bounds, engine);
            check(difference <= toleranceOf(engine, scale),
                  Strings::concat("engine ",
                                  std::to_string((int) engine),
                                  " at scale ",
                                  std::to_string((int) scale),
                                  ": differs by ",
                                  std::to_string(difference)));
        }
    }
}

void checkSameText(const Draw& draw,
                   int tolerance = routeTolerance,
                   const Rect& bounds = textBounds)
{
    auto sameForAll = [tolerance](Text::GlyphEngine, float) { return tolerance; };
    checkSameText(draw, sameForAll, bounds);
}

// The edges of two glyphs share a pixel in the Windows fonts here, a translucent
// fill over another though the text is opaque. The two renderers can round such a
// pixel in opposite directions, seen with each engine at one scale only.
int crossingEdgesTolerance(Text::GlyphEngine engine, float scale)
{
    auto crossingScale = engine == Text::GlyphEngine::Canvas ? 1.f : 2.f;
    auto edgesCross = Platform::isWindows() && scale == crossingScale;

    return edgesCross ? overlappingTranslucentTolerance : routeTolerance;
}

// Every glyph of `points` in turn at one place, each a string of its own.
void drawPile(UI::Graphics& g, float points, Point at, int count = 62)
{
    g.setFont(fontOf(points));

    for (auto i = 0; i < count; ++i)
    {
        g.setColour({(float) (i % 3) * 0.4f, (float) (i % 5) * 0.2f, 0.3f});
        g.drawText(std::string_view {alphabet}.substr((std::size_t) i, 1), at);
    }
}

// More than the largest atlas holds, at a scale of 1.
void drawPastTheAtlas(UI::Graphics& g)
{
    for (auto points: {600.f, 610.f, 620.f})
        drawPile(g, points, {-100.f, 200.f});
}

void drawCaption(UI::Graphics& g)
{
    g.setColour({0.1f, 0.2f, 0.5f});
    g.setFont(fontOf(11.f));
    g.drawText("Quartz", {2.f, 12.f});
    g.drawText("jumpy", {2.3f, 25.f});
}
} // namespace

auto tTones = test("CanvasText/everyColourMatchesTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto write = [](UI::Graphics& g)
    {
        g.setFont(fontOf(10.f));

        auto y = 9.f;

        for (auto colour: {Color::black(),
                           Color {0.5f, 0.5f, 0.45f},
                           Color::white(),
                           Color {0.9f, 0.2f, 0.1f}})
        {
            g.setColour(colour);
            g.drawText("Wavy gjQ&", {1.f, y});
            y += 10.f;
        }
    };

    auto writeOnAFill = [write](UI::Graphics& g)
    {
        g.fillAll({0.3f, 0.5f, 0.6f});
        write(g);
    };

    checkSameText(write, crossingEdgesTolerance);

    // A glyph's edge is a translucent fill over the one below.
    checkSameText(writeOnAFill, overlappingTranslucentTolerance);
};

auto tFonts = test("CanvasText/fontsAndAreasMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    checkSameText(
        [](UI::Graphics& g)
        {
            g.setColour({0.2f, 0.1f, 0.4f});
            g.setFont({.pointSize = 9.f, .style = FontStyle::Bold});
            g.drawText("Bold", {1.f, 9.f});
            g.setFont({.pointSize = 12.f, .style = FontStyle::Italic});
            g.drawText("Lean", {28.f, 10.f});
            g.setFont({.pointSize = 8.f, .letterSpacing = 1.3f});
            g.drawText("wide", {1.f, 20.f});
            g.setFont(fontOf(24.f));
            g.drawText("Ag", {0.f, 14.f, 60.f, 30.f}, Justification::Centred);
        },
        crossingEdgesTolerance);
};

auto tFractions = test("CanvasText/fractionalPlacesMatchTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto draw = [](UI::Graphics& g)
    {
        g.setFont(fontOf(10.f));
        g.setColour(Color::black());

        for (auto i = 0; i < 4; ++i)
        {
            auto scope = UI::Graphics::ScopedState {g};
            auto step = (float) i;
            g.translate(1.f + step * 0.3f, 9.f + step * 10.4f);
            g.drawText("ill Wm", {step * 0.13f, 0.f});
        }
    };

    for (auto offset: {0.f, 0.25f, 0.5f, 0.875f})
        checkSameText(draw, routeTolerance, {10.f + offset, 20.f + offset, 60, 44});
};

auto tTranslucent = test("CanvasText/translucentTextMatchesTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    checkSameText(
        [](UI::Graphics& g)
        {
            g.fillAll({0.8f, 0.7f, 0.2f, 0.5f});
            g.setFont(fontOf(22.f));
            g.setColour({0.1f, 0.2f, 0.7f, 0.6f});
            g.drawText("Faint", {1.f, 20.f});
        },
        overlappingTranslucentTolerance);
};

auto tPile = test("CanvasText/overlappingTranslucentTextBlendsInOrder") = []
{
    if (!hasDevice())
        return;

    checkSameText(
        [](UI::Graphics& g)
        {
            g.fillAll({0.8f, 0.7f, 0.2f, 0.5f});
            g.setFont({.pointSize = 22.f, .letterSpacing = -4.f});
            g.setColour({0.1f, 0.2f, 0.7f, 0.6f});
            g.drawText("Overlap", {1.f, 20.f});
            g.setColour({0.9f, 0.1f, 0.2f, 0.3f});
            g.drawText("Again", {3.f, 26.f});
        },
        pileTolerance);
};

auto tRectClip = test("CanvasText/aRectClipMatchesTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    checkSameText(
        [](UI::Graphics& g)
        {
            g.setFont(fontOf(20.f));
            g.setColour(Color::black());

            {
                auto scope = UI::Graphics::ScopedState {g};
                g.reduceClipRegion({5.f, 6.f, 21.f, 9.f});
                g.drawText("Clipped", {1.f, 18.f});
            }

            g.drawText("Whole", {1.f, 38.f});
        });
};

auto tRoundedClip = test("CanvasText/aRoundedClipMatchesTheNormalRenderer") = []
{
    if (!hasDevice())
        return;

    auto clipped = [](const Draw& draw)
    {
        return [draw](UI::Graphics& g)
        {
            g.reduceClipRegion({4.f, 4.f, 50.f, 36.f}, CornerRadii::all(16.f));
            g.setColour(Color::black());
            draw(g);
        };
    };

    auto fill = clipped([](UI::Graphics& g) { g.fillAll(Color::black()); });
    auto write = clipped(
        [](UI::Graphics& g)
        {
            g.setFont(fontOf(30.f));
            g.drawText("MWMW", {0.f, 24.f});
            g.drawText("MWMW", {0.f, 46.f});
        });

    auto shape = Fixture {fill}.render(2.f);
    auto expected = Fixture {write, false}.render(2.f);
    auto actual = Fixture {write}.render(2.f);
    auto atEdges = 0;
    auto elsewhere = 0;

    for (auto y = 0; y < shape.height(); ++y)
    {
        for (auto x = 0; x < shape.width(); ++x)
        {
            auto cover = shape.at(x, y).r;
            auto apart = std::abs(expected.at(x, y).r - actual.at(x, y).r);
            auto& worst = cover > 0.001f && cover < 0.999f ? atEdges : elsewhere;
            worst = std::max(worst, (int) std::lround(apart * 255.f));
        }
    }

    // The normal renderer takes a corner's distance for its coverage.
    auto cornersApart =
        Testing::largestDifference(shape, Fixture {fill, false}.render(2.f));

    check(inkedPixels(expected) > 0);
    check(elsewhere <= routeTolerance, std::to_string(elsewhere));
    check(atEdges <= cornersApart + routeTolerance, std::to_string(atEdges));
};

auto tGradient = test("CanvasText/textTakesTheColourAndNotTheGradient") = []
{
    if (!hasDevice())
        return;

    checkSameText(
        [](UI::Graphics& g)
        {
            g.setColour({0.1f, 0.5f, 0.2f});
            g.setGradient(Gradient::vertical(red, blue, {0.f, 0.f, 60.f, 44.f}));
            g.setFont(fontOf(18.f));
            g.drawText("Plain", {1.f, 20.f});
        });
};

auto tBlend = test("CanvasText/textTakesTheBlendMode") = []
{
    if (!hasDevice())
        return;

    auto drawIn = [](BlendMode mode)
    {
        return [mode](UI::Graphics& g)
        {
            g.fillAll(red);
            g.setColour(Color::white());
            g.setFont(fontOf(20.f));
            g.setBlendMode(mode);
            g.drawText("Hole", {1.f, 20.f});
        };
    };

    auto plain = Fixture {[](UI::Graphics& g) { g.fillAll(red); }};

    for (auto scale: {1.f, 2.f})
    {
        auto expected = Fixture {drawIn(BlendMode::normal), false}.render(scale);
        auto cut = Fixture {drawIn(BlendMode::clear)}.render(scale);
        auto kept = Fixture {drawIn(BlendMode::multiply)}.render(scale);

        check(Testing::largestDifference(expected, cut)
                  <= overlappingTranslucentTolerance,
              "clear cuts the glyphs out");
        check(Testing::largestDifference(plain.render(scale), kept)
                  <= routeTolerance,
              "multiplying by white changes nothing");
    }
};

auto tOutside = test("CanvasText/textPastTheEdgesIsCut") = []
{
    if (!hasDevice())
        return;

    checkSameText(
        [](UI::Graphics& g)
        {
            g.setFont(fontOf(24.f));
            g.setColour(Color::black());
            g.drawText("jgpqy left", {-9.f, -1.5f});
            g.drawText("right side", {30.f, 25.f});
            g.drawText("below", {-20.f, 50.f});
        });
};

auto tNothing = test("CanvasText/emptyAndFarTextDrawsNothing") = []
{
    if (!hasDevice())
        return;

    auto log = Testing::LogCapture {};
    auto advance = 0.f;
    auto measured = 0.f;

    auto fixture = Fixture {[&](UI::Graphics& g)
                            {
                                g.setColour(Color::black());
                                check(g.drawText("", {5.f, 20.f}) == 0.f);
                                g.drawText("   ", {5.f, 20.f});
                                g.drawText("Far", {500.f, 20.f});
                                g.drawText("Far", {5.f, 1e30f});
                                g.drawText("Far", {-1e30f, 20.f});
                                advance = g.drawText("Canvas", {5.f, -400.f});
                                measured = g.measureText("Canvas");
                            }};

    check(inkedPixels(fixture.render()) == 0);
    check(measured > 0.f);
    check(advance == measured);
    check(log.count("is not supported") == 0);
};

auto tColour = test("CanvasText/colourGlyphsMatchTheNormalRenderer") = []
{
    if (!hasDevice() || !hasColourGlyphs())
        return;

    auto log = Testing::LogCapture {};

    checkSameText(
        [](UI::Graphics& g)
        {
            g.setColour({0.7f, 0.1f, 0.3f});
            g.setFont(fontOf(14.f));
            g.drawText(grinning + "ab" + sunglasses, {1.f, 14.f});
            g.setGradient(Gradient::vertical(red, blue, {0.f, 0.f, 60.f, 44.f}));
            g.setFont(fontOf(17.5f));
            g.drawText("x" + sunglasses + grinning, {2.4f, 38.3f});
        });

    check(log.count("is not supported") == 0);
};

auto tColourAlpha = test("CanvasText/colourGlyphsTakeTheAlphaOfTheColour") = []
{
    if (!hasDevice() || !hasColourGlyphs())
        return;

    checkSameText(
        [](UI::Graphics& g)
        {
            g.fillAll({0.8f, 0.7f, 0.2f, 0.5f});
            g.setColour({0.1f, 0.2f, 0.7f, 0.6f});
            g.setFont(fontOf(24.f));
            g.drawText("i" + grinning, {1.f, 30.f});
        },
        overlappingTranslucentTolerance);
};

auto tColourOrder = test("CanvasText/colourGlyphsOverlapTextInOrder") = []
{
    if (!hasDevice() || !hasColourGlyphs())
        return;

    auto parts = Vector<std::string> {"W", grinning, "M", sunglasses, "W"};
    auto prepare = [](UI::Graphics& g)
    {
        g.setColour({0.1f, 0.3f, 0.6f});
        g.setFont({.pointSize = 24.f, .letterSpacing = -12.f});
    };
    auto whole = [=](UI::Graphics& g)
    {
        prepare(g);
        auto text = std::string {};

        for (const auto& part: parts)
            text += part;

        g.drawText(text, {4.f, 30.f});
    };

    // The normal renderer draws the colour glyphs of a string over the others, but
    // everything below a fill before the fill, even one too faint to show.
    auto apart = [=](UI::Graphics& g)
    {
        auto drawn = std::string {};

        for (const auto& part: parts)
        {
            prepare(g);
            drawn += part;
            auto x = 4.f + g.measureText(drawn) - g.measureText(part);
            g.drawText(part, {x, 30.f});
            g.fillAll({0.f, 0.f, 0.f, 0.0001f});
        }
    };

    for (auto scale: {1.f, 2.f})
    {
        auto recorded = Fixture {apart, false};
        auto onCanvas = Fixture {whole};
        recorded.content.setBounds(textBounds);
        onCanvas.content.setBounds(textBounds);
        auto difference = Testing::largestDifference(recorded.render(scale),
                                                     onCanvas.render(scale));
        check(difference <= overlappingTranslucentTolerance,
              std::to_string(difference));
    }
};

auto tColourClip = test("CanvasText/colourGlyphsAreClippedAndCut") = []
{
    if (!hasDevice() || !hasColourGlyphs())
        return;

    checkSameText(
        [](UI::Graphics& g)
        {
            g.setFont(fontOf(24.f));
            g.setColour(Color::black());

            {
                auto scope = UI::Graphics::ScopedState {g};
                g.reduceClipRegion({5.f, 6.f, 21.f, 9.f});
                g.drawText(grinning, {1.f, 20.f});
            }

            g.drawText(sunglasses, {-12.f, 1.f});
            g.drawText(grinning, {45.f, 50.f});
        });
};

auto tColourBlend = test("CanvasText/colourGlyphsTakeTheBlendMode") = []
{
    if (!hasDevice() || !hasColourGlyphs())
        return;

    auto drawIn = [](BlendMode mode, bool drawsGlyph)
    {
        return [=](UI::Graphics& g)
        {
            g.fillAll(red);
            g.setBlendMode(mode);
            g.setFont(fontOf(24.f));

            if (drawsGlyph)
                g.drawText(grinning, {4.f, 25.f});
        };
    };

    auto plain = Fixture {drawIn(BlendMode::normal, false)}.render();
    auto behind = Fixture {drawIn(BlendMode::destinationOver, true)}.render();
    auto darker = Fixture {drawIn(BlendMode::multiply, true)}.render();

    check(Testing::largestDifference(plain, behind) == 0,
          "nothing shows behind an opaque fill");
    check(Testing::largestDifference(plain, darker) > 0);
};

auto tMixed = test("CanvasText/normalAndCanvasTextShareAFrame") = []
{
    if (!hasDevice())
        return;

    // The canvas's glyphs outgrow the first atlas between those of the layer and
    // those of the host's own pass.
    auto render = [](bool onCanvas, float scale)
    {
        auto fixture = Fixture {[](UI::Graphics& g)
                                {
                                    drawPile(g, 90.f, {-10.f, 40.f});
                                    drawCaption(g);
                                },
                                onCanvas};
        fixture.content.drawOver = [](UI::Graphics& g)
        {
            g.setColour(red);
            g.setFont(fontOf(11.f));
            g.drawText("Over", {8.f, 20.f});
        };

        auto grouped = Painted {drawCaption};
        auto group = Layer {fixture.host.root};
        fixture.host.root.addAndMakeVisible(grouped);
        grouped.setBounds({0.f, 50.f, side, 30.f});
        group.setBounds({0.f, 50.f, side, 30.f});
        group.setContent(&grouped);

        auto cover = Painted {[&](UI::Graphics& g)
                              {
                                  g.drawLayer(group);
                                  g.setColour(blue);
                                  g.setFont(fontOf(13.f));
                                  g.drawText("Beside", {30.f, 12.f});
                              }};
        fixture.host.root.addAndMakeVisible(cover);
        cover.setBounds({0.f, 0.f, side, side});

        return fixture.render(scale);
    };

    for (auto scale: {1.f, 2.f})
    {
        auto difference =
            Testing::largestDifference(render(false, scale), render(true, scale));
        check(difference <= pileTolerance, std::to_string(difference));
    }
};

auto tEvicted = test("CanvasText/textWaitingToBeShownOutlivesTheAtlas") = []
{
    if (!hasDevice())
        return;

    auto expected = Fixture {drawCaption, false}.render();
    auto fixture = Fixture {drawCaption};
    auto crowd = Painted {[](UI::Graphics&) {}};
    crowd.setPaintedOnCanvas(true);
    fixture.host.root.addAndMakeVisible(crowd);
    crowd.setBounds({60.f, 0.f, 20.f, 20.f});
    fixture.render();

    crowd.draw = drawPastTheAtlas;
    crowd.repaint();
    fixture.content.repaint();
    fixture.host.paintDirtyComponents();

    auto image = fixture.render();
    auto worst = 0;

    for (auto y = 20; y < 50; ++y)
        for (auto x = 10; x < 50; ++x)
            worst = std::max(
                worst,
                (int) std::lround(std::abs(expected.at(x, y).r - image.at(x, y).r)
                                  * 255.f));

    check(worst <= routeTolerance, std::to_string(worst));
};

void drawColourCaption(UI::Graphics& g)
{
    g.setColour({0.1f, 0.2f, 0.5f});
    g.setFont(fontOf(11.f));
    g.drawText("a " + grinning + " b", {2.f, 12.f});
    g.drawText(sunglasses + " c", {2.3f, 25.f});
}

int worstWithin(const eacp::Graphics::Image& a,
                const eacp::Graphics::Image& b,
                const Rect& area)
{
    auto worst = 0.f;

    for (auto y = (int) area.y; y < (int) area.bottom(); ++y)
    {
        for (auto x = (int) area.x; x < (int) area.right(); ++x)
        {
            auto first = a.at(x, y);
            auto second = b.at(x, y);
            worst = std::max({worst,
                              std::abs(first.r - second.r),
                              std::abs(first.g - second.g),
                              std::abs(first.b - second.b)});
        }
    }

    return (int) std::lround(worst * 255.f);
}

auto tColourAtlas = test("CanvasText/colourGlyphsOutliveAtlasGrowthAndEviction") = []
{
    if (!hasDevice() || !hasColourGlyphs())
        return;

    auto drawPastTheFirstAtlas = [](UI::Graphics& g)
    { drawPile(g, 90.f, {-10.f, 200.f}); };

    for (auto scale: {1.f, 2.f})
    {
        for (const auto& fillAtlas:
             {Draw {drawPastTheFirstAtlas}, Draw {drawPastTheAtlas}})
        {
            auto expected = Fixture {drawColourCaption, false}.render(scale);
            auto fixture = Fixture {drawColourCaption};
            auto crowd = Painted {[](UI::Graphics&) {}};
            crowd.setPaintedOnCanvas(true);
            fixture.host.root.addAndMakeVisible(crowd);
            crowd.setBounds({60.f, 0.f, 20.f, 20.f});
            fixture.render(scale);

            // Both paint before either is shown.
            crowd.draw = fillAtlas;
            crowd.repaint();
            fixture.content.repaint();

            auto content =
                Rect {10.f * scale, 20.f * scale, 40.f * scale, 30.f * scale};
            auto apart = worstWithin(expected, fixture.render(scale), content);
            check(apart <= routeTolerance, std::to_string(apart));
        }
    }
};

auto tColourGrowth = test("CanvasText/colourGlyphsLargerThanTheAtlasMatch") = []
{
    if (!hasDevice() || !hasColourGlyphs())
        return;

    auto draw = [](UI::Graphics& g)
    {
        g.setColour(Color::black());
        g.setFont(fontOf(12.f));
        g.drawText(grinning, {2.f, 14.f});

        for (auto points = 100.f; points < 160.f; points += 4.f)
        {
            g.setFont(fontOf(points));
            g.drawText(sunglasses, {-points * 0.5f, 60.f});
        }

        g.setFont(fontOf(12.f));
        g.drawText(sunglasses, {20.f, 40.f});
    };

    checkSameText(draw, overlappingTranslucentTolerance);
};

auto tTooLarge = test("CanvasText/aStringLargerThanTheAtlasIsDrawnWhole") = []
{
    if (!hasDevice())
        return;

    constexpr auto points = 1100.f;
    constexpr auto step = 1.f;
    auto at = Point {-200.1f, 350.f};
    auto faint = Color {0.f, 0.f, 0.f, 0.05f};

    auto whole = Fixture {[&](UI::Graphics& g)
                          {
                              auto font = fontOf(points);
                              g.setFont(font);
                              font.letterSpacing = step - g.measureText("0");
                              g.setFont(font);
                              g.setColour(faint);
                              g.drawText(alphabet, at);
                          }};
    auto apart = Fixture {[&](UI::Graphics& g)
                          {
                              g.setFont(fontOf(points));
                              g.setColour(faint);

                              for (auto i = 0; i < (int) alphabet.size(); ++i)
                                  g.drawText(alphabet.substr((std::size_t) i, 1),
                                             {at.x + (float) i * step, at.y});
                          }};

    auto expected = apart.render();
    check(inkedPixels(expected) > 0);
    check(Testing::largestDifference(expected, whole.render()) == 0);
};

auto tKept = test("CanvasText/aShownCanvasKeepsItsTextWithoutARepaint") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {drawCaption};
    auto beside = Painted {[](UI::Graphics&) {}};
    fixture.host.root.addAndMakeVisible(beside);
    beside.setBounds({60.f, 0.f, 20.f, 10.f});
    auto first = fixture.render();

    beside.draw = [](UI::Graphics& g) { drawPile(g, 90.f, {0.f, 200.f}); };
    beside.repaint();

    check(Testing::largestDifference(first, fixture.render()) == 0);
    check(fixture.content.paints == 1);
};

auto tScale = test("CanvasText/textPaintedAheadTakesTheScaleOfTheFrame") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {drawCaption};
    fixture.host.paintDirtyComponents();

    for (auto scale: {2.f, 1.f})
    {
        auto expected = Fixture {drawCaption, false}.render(scale);
        check(Testing::largestDifference(expected, fixture.render(scale))
              <= routeTolerance);
    }
};

auto tEngine = test("CanvasText/aChangeOfGlyphEngineDrawsTheTextAgain") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {drawCaption};
    auto recorded = Fixture {drawCaption, false};
    fixture.render();
    recorded.render();

    fixture.host.setGlyphEngine(Text::GlyphEngine::Canvas);
    recorded.host.setGlyphEngine(Text::GlyphEngine::Canvas);

    check(Testing::largestDifference(recorded.render(), fixture.render())
          <= routeTolerance);

    auto settled = fixture.content.paints;
    check(settled > 1);

    fixture.render();
    check(fixture.content.paints == settled);
};

auto tDevice = test("CanvasText/aRestoredDeviceDrawsTheTextAgain") = []
{
    if (!hasDevice())
        return;

    auto fixture = Fixture {drawCaption};
    auto first = fixture.render();
    fixture.content.repaint();
    fixture.host.paintDirtyComponents();
    fixture.host.deviceRestored();

    check(inkedPixels(first) > 0);
    check(Testing::largestDifference(first, fixture.render()) == 0);
};
} // namespace CanvasTextTests
