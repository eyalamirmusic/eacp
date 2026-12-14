#include <eacp/Core/Maths/Maths.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

// A card on a board, moved, zoomed and turned by gestures attached to the
// board: one finger (or the mouse) pans it, two pinch and rotate it at once,
// a double tap puts it back and a long press changes its colour. On a Mac the
// trackpad's pinch zooms it too. The slider under the board is inside the same
// tree and keeps its own drags: dragged along, it slides; dragged across, the
// board's pan takes the finger and the slider is put back.

namespace GesturesDemo
{
using namespace eacp;

namespace
{
constexpr auto cardSize = 160.f;
constexpr auto padding = 12.f;

const auto cardColours = std::to_array<UI::Color>({
    {0.36f, 0.72f, 0.98f},
    {0.95f, 0.36f, 0.42f},
    {0.52f, 0.86f, 0.46f},
    {0.98f, 0.76f, 0.30f},
});

std::string phaseName(UI::GesturePhase phase)
{
    switch (phase)
    {
        case UI::GesturePhase::began:
            return "began";
        case UI::GesturePhase::changed:
            return "changed";
        case UI::GesturePhase::ended:
            return "ended";
        case UI::GesturePhase::cancelled:
            return "cancelled";
    }

    return {};
}

struct Board final : UI::Component
{
    Board()
    {
        pan.onPan = [this](const UI::PanEvent& event)
        {
            offset = offset + event.delta;
            report(Strings::format("pan {}  {} fingers  velocity {:.0f}, {:.0f}",
                                   phaseName(event.phase),
                                   event.pointerCount,
                                   event.velocity.x,
                                   event.velocity.y));
        };

        pinch.onPinch = [this](const UI::PinchEvent& event)
        {
            zoom = std::clamp(zoom * event.scaleStep, 0.25f, 4.f);
            report(Strings::format(
                "pinch {}  scale {:.2f}", phaseName(event.phase), event.scale));
        };

        rotation.onRotate = [this](const UI::RotationEvent& event)
        {
            angle += event.angleStep;
            report(Strings::format("rotate {}  {:.0f} degrees",
                                   phaseName(event.phase),
                                   Maths::degrees(event.angle)));
        };

        doubleTap.setTapsRequired(2);
        doubleTap.onTap = [this](const UI::TapEvent&)
        {
            offset = {};
            zoom = 1.f;
            angle = 0.f;
            report("double tap: reset");
        };

        longPress.onLongPress = [this](const UI::LongPressEvent& event)
        {
            if (event.phase == UI::GesturePhase::began)
                colour = (colour + 1) % (int) cardColours.size();

            report("long press " + phaseName(event.phase));
        };
    }

    void paint(UI::Graphics& g) override
    {
        auto area = getLocalBounds();

        g.fillAll(getHostTheme().get(UI::ThemeKeys::panel));

        auto size = cardSize * zoom;
        auto centre = area.center() + offset;
        auto card =
            UI::Rect {centre.x - size * 0.5f, centre.y - size * 0.5f, size, size};

        g.setColour(cardColours[(size_t) colour]);
        g.fillRoundedRect(card, 12.f * zoom);

        auto reach = size * 0.45f;
        auto tip = UI::Point {centre.x + reach * std::cos(angle),
                              centre.y + reach * std::sin(angle)};

        g.setColour(UI::Color::gray(0.1f));
        g.drawLine(centre, tip, 4.f);

        g.setColour(getHostTheme().get(UI::ThemeKeys::text));
        g.drawText(
            lastEvent, area.inset(padding).fromTop(24.f), UI::Justification::Left);
    }

    void report(const std::string& text)
    {
        lastEvent = text;
        repaint();
    }

    UI::PanGesture pan {*this};
    UI::PinchGesture pinch {*this};
    UI::RotationGesture rotation {*this};
    UI::TapGesture doubleTap {*this};
    UI::LongPressGesture longPress {*this};

    UI::Point offset;
    float zoom = 1.f;
    float angle = 0.f;
    int colour = 0;
    std::string lastEvent = "Pan, pinch, rotate, double tap or long press";
};

struct DemoRoot final : UI::Component
{
    DemoRoot()
    {
        hint.setThemeColour(UI::ThemeKeys::dimText);
        addChildren({board, slider, hint});
    }

    void resized() override
    {
        auto area = getLocalBounds().inset(padding);
        hint.setBounds(area.removeFromBottom(24.f));
        slider.setBounds(area.removeFromBottom(40.f));
        area.removeFromBottom(padding);
        board.setBounds(area);
    }

    Board board;
    UI::Slider slider;
    UI::Label hint {"The slider keeps drags along it; across it, the board pans."};
};
} // namespace
} // namespace GesturesDemo

EACP_DEMO(Gestures)
{
    return Graphics::runWindowedApp<UI::HostFor<DemoRoot>>(
        Graphics::WindowOptions {
            .title = "eacp UI - gestures", .width = 720, .height = 640},
        UI::HostOptions {.fontPointSize = 13.f});
}
