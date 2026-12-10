#include <eacp/Core/Utils/Strings.h>
#include <eacp/GPU/GPU.h>
#include <eacp/UI/Render/ImmediateCanvas.h>

#include <Gallery/Demo.h>
#include <Gallery/Palette.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

// Every finger on the screen as a disc and a label, through View's touch API:
// one TouchEvent per finger, each with its own id from touchBegan to
// touchEnded. The corner line counts them and prints the safe-area insets, and
// keeps clear of them. On a desktop the mouse is one finger.

namespace TouchDemoDemo
{
using namespace eacp;
using namespace Graphics;

namespace
{
constexpr auto background = Color {0.08f, 0.09f, 0.12f};
constexpr auto labelColor = Color::gray(0.92f);
constexpr auto mouseId = -1;
constexpr auto smallestDisc = 12.f;
constexpr auto largestDisc = 120.f;
constexpr auto discWithoutRadius = 36.f;

float discRadius(float touchRadius)
{
    return touchRadius > 0.f ? std::clamp(touchRadius, smallestDisc, largestDisc)
                             : discWithoutRadius;
}

struct Finger final
{
    int id = 0;
    Point pos;
    float radius = 0.f;
};

struct TouchView final : GPU::GPUView
{
    TouchView()
    {
        setSampleCount(1);
        setHandlesMouseEvents(true);
        setHandlesTouchEvents(true);
    }

    void touchBegan(const TouchEvent& event) override
    {
        fingers.add({event.id, event.pos, event.radius});
        repaint();
    }

    void touchMoved(const TouchEvent& event) override
    {
        if (auto* finger = find(event.id))
        {
            finger->pos = event.pos;
            finger->radius = event.radius;
        }

        repaint();
    }

    void touchEnded(const TouchEvent& event) override { lift(event.id); }

    void mouseDown(const MouseEvent& event) override
    {
        fingers.add({mouseId, event.pos});
        repaint();
    }

    void mouseDragged(const MouseEvent& event) override
    {
        if (auto* finger = find(mouseId))
            finger->pos = event.pos;

        repaint();
    }

    void mouseUp(const MouseEvent&) override { lift(mouseId); }

    void safeAreaInsetsChanged() override { repaint(); }
    void resized() override { repaint(); }

    Finger* find(int id)
    {
        return fingers.findIf([id](const Finger& finger)
                              { return finger.id == id; });
    }

    void lift(int id)
    {
        fingers.eraseIf([id](const Finger& finger) { return finger.id == id; });
        repaint();
    }

    void render(GPU::Frame& frame) override
    {
        auto pass = frame.beginPass({background});

        if (!canvas.begin(frame, pass))
            return;

        auto size = frame.logicalSize();

        for (auto& finger: fingers)
            drawFinger(finger, size);

        drawStatus(size);
        canvas.end();
    }

    void drawFinger(const Finger& finger, Point size)
    {
        auto& shapes = canvas.shapes();
        auto& text = canvas.text();
        auto radius = discRadius(finger.radius);
        auto color = Gallery::paletteColour(finger.id);
        auto ring = radius + 6.f;
        auto [x, y] = finger.pos;

        shapes.fillCircle(finger.pos, radius, color.withAlpha(0.55f));
        shapes.drawCircle(finger.pos, ring, color, 3.f);

        auto label = Strings::concat("#",
                                     finger.id,
                                     " ",
                                     std::lround(x),
                                     ",",
                                     std::lround(y),
                                     " r",
                                     std::lround(finger.radius));
        auto width = text.measure(label);
        auto right = size.x - getSafeAreaInsets().right;
        auto left =
            x + ring + 8.f + width < right ? x + ring + 8.f : x - ring - 8.f - width;

        text.draw(label, {left, y - ring - 8.f}, labelColor);
    }

    void drawStatus(Point size)
    {
        auto& text = canvas.text();
        auto insets = getSafeAreaInsets();
        auto margin = 26.f;
        auto height = text.lineHeight();
        auto left = insets.left + margin;
        auto top = size.y - insets.bottom - margin - height * 2.f;

        auto lines = std::array {Strings::concat(fingers.size(),
                                                 " touch",
                                                 fingers.size() == 1 ? "" : "es"),
                                 Strings::concat("safe area t",
                                                 std::lround(insets.top),
                                                 " l",
                                                 std::lround(insets.left),
                                                 " b",
                                                 std::lround(insets.bottom),
                                                 " r",
                                                 std::lround(insets.right))};

        auto width = std::max(text.measure(lines[0]), text.measure(lines[1]));

        canvas.shapes().fillRect(
            {left - 10.f, top - 8.f, width + 20.f, height * 2.f + 16.f},
            Color {1.f, 1.f, 1.f, 0.08f},
            8.f);

        for (auto& line: lines)
        {
            text.draw(line, {left, top + text.ascent()}, labelColor);
            top += height;
        }
    }

    UI::ImmediateCanvas canvas {15.f};
    Vector<Finger> fingers;
};

WindowOptions windowOptions()
{
    auto options = WindowOptions {};

    options.width = 900;
    options.height = 600;
    options.title = "Touch Demo";
    options.backgroundColor = background;

    return options;
}
} // namespace
} // namespace TouchDemoDemo

EACP_DEMO(TouchDemo)
{
    return runWindowedApp<TouchView>(windowOptions());
}
