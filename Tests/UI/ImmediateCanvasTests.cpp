#include "Common.h"

#include <eacp/GPU/GPU.h>

#include <NanoTest/NanoTest.h>

#include <cmath>
#include <functional>

// ImmediateCanvas in a plain GPUView: shapes and text drawn into the frame's
// pass, sized to the frame, the view transform applied to the shapes, the text
// over them, and ShapeBatch's circles where their centre and radius say.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace ImmediateCanvasTests
{
using AffineTransform = GPUWidgets::AffineTransform;

const auto black = Color {0.f, 0.f, 0.f, 1.f};

struct CanvasView final : GPU::GPUView
{
    CanvasView()
    {
        setSampleCount(1);
        setBounds({0.f, 0.f, 120.f, 80.f});
    }

    void render(GPU::Frame& frame) override
    {
        auto pass = frame.beginPass({black});

        if (!canvas.begin(frame, pass, view))
            return;

        draw(canvas);
        canvas.end();
    }

    eacp::Graphics::Image frame() { return renderToImage(1.f); }

    std::function<void(ImmediateCanvas&)> draw = [](ImmediateCanvas&) {};
    AffineTransform view;
    ImmediateCanvas canvas {16.f};
};

bool isCanvasColour(const Color& actual, const Color& expected)
{
    auto near = [](float a, float b) { return std::abs(a - b) < 0.02f; };
    return near(actual.r, expected.r) && near(actual.g, expected.g)
           && near(actual.b, expected.b);
}

auto tDrawsCircles = test("ImmediateCanvas/drawsCirclesAroundTheirCentre") = []
{
    if (!hasDevice())
        return;

    auto view = CanvasView {};

    view.draw = [](ImmediateCanvas& canvas)
    {
        canvas.shapes().fillCircle({30.f, 40.f}, 20.f, red);
        canvas.shapes().drawCircle({90.f, 40.f}, 20.f, blue, 4.f);
    };

    auto image = view.frame();

    check(isCanvasColour(image.at(30, 40), red));
    check(isCanvasColour(image.at(30, 22), red), "the top of the disc");
    check(isCanvasColour(image.at(12, 22), black), "but not its box's corner");

    check(isCanvasColour(image.at(90, 22), blue), "the ring's top");
    check(isCanvasColour(image.at(90, 40), black), "and nothing inside it");
    check(isCanvasColour(image.at(73, 23), black), "nor in its box's corner");
};

auto tAppliesTheView = test("ImmediateCanvas/drawsShapesThroughTheView") = []
{
    if (!hasDevice())
        return;

    auto view = CanvasView {};
    view.view = AffineTransform::translation(60.f, 40.f);
    view.draw = [](ImmediateCanvas& canvas)
    { canvas.shapes().fillRect({0.f, 0.f, 20.f, 20.f}, red); };

    auto image = view.frame();

    check(isCanvasColour(image.at(70, 50), red));
    check(isCanvasColour(image.at(10, 10), black));
};

auto tDrawsTextOverShapes = test("ImmediateCanvas/drawsTextOverItsShapes") = []
{
    if (!hasDevice())
        return;

    auto view = CanvasView {};

    view.draw = [](ImmediateCanvas& canvas)
    {
        auto& text = canvas.text();
        text.draw("HHHH", {10.f, 20.f + text.ascent()}, Color::white());
        canvas.shapes().fillRect({0.f, 0.f, 120.f, 80.f}, red);
    };

    auto image = view.frame();
    auto litByText = 0;

    for (auto y = 20; y < 40; ++y)
        for (auto x = 10; x < 60; ++x)
            if (image.at(x, y).g > 0.5f)
                ++litByText;

    check(litByText > 0, "text drawn before a shape still lands on top of it");
    check(isCanvasColour(image.at(100, 70), red));
};
} // namespace ImmediateCanvasTests
