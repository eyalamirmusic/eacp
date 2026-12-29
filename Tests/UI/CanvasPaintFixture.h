#pragma once

#include "Common.h"

#include <eacp/TestSupport/Pixels.h>

#include <NanoTest/NanoTest.h>

#include <functional>
#include <string>

// Components painted on a canvas and by the normal renderer, to compare.
namespace CanvasPaintTests
{
using namespace eacp;
using namespace eacp::UI;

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

// SwiftShader moves a quad's corners to the nearest 1/16 of a pixel, so what the
// normal renderer draws at another fraction lands up to 1/32 of a pixel off.
inline bool isOnSwiftShader()
{
    auto name = Strings::toLower(GPU::Device::shared().name());
    return name.find("swiftshader") != std::string::npos;
}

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

inline int inkedPixels(const eacp::Graphics::Image& image)
{
    auto isInked = [](const Color& c)
    { return !Testing::isNearColor(c, Color::white()); };

    return Testing::countPixels(image, isInked);
}

inline int routeDifference(const Draw& draw,
                           float scale,
                           const Rect& bounds,
                           Text::GlyphEngine engine = Text::GlyphEngine::Platform)
{
    auto recorded = Fixture {draw, false};
    auto onCanvas = Fixture {draw};

    recorded.host.setGlyphEngine(engine);
    onCanvas.host.setGlyphEngine(engine);
    recorded.content.setBounds(bounds);
    onCanvas.content.setBounds(bounds);

    auto expected = recorded.render(scale);
    auto actual = onCanvas.render(scale);

    nano::check(inkedPixels(expected) > 0, "the scene draws something");

    return Testing::largestDifference(expected, actual);
}
} // namespace CanvasPaintTests
