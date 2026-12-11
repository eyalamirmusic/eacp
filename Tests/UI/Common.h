#pragma once

#include <eacp/Core/Maths/Maths.h>
#include <eacp/UI/UI.h>

#include <cmath>
#include <cstdint>
#include <string>

inline bool hasDevice()
{
    return eacp::GPU::Device::shared().isValid();
}

inline bool isNear(float a, float b, float tolerance = 0.01f)
{
    return eacp::Maths::nearlyEqual(a, b, tolerance);
}

// A host with nothing painted yet, white, for a tree to be put in.
inline void
    settle(eacp::UI::ComponentHost& host, eacp::UI::Component& root, float size)
{
    host.setBackgroundColour(eacp::Graphics::Color::white());
    host.setBounds({0.f, 0.f, size, size});
    host.resized();
    host.setRootComponent(root);
    root.setBounds({0.f, 0.f, size, size});
}

inline const auto red = eacp::Graphics::Color::red();
inline const auto green = eacp::Graphics::Color::green();
inline const auto blue = eacp::Graphics::Color::blue();

inline eacp::Graphics::MouseEvent mouseAt(eacp::Graphics::Point position,
                                          int clickCount = 1)
{
    auto event = eacp::Graphics::MouseEvent {};

    event.pos = position;
    event.downPos = position;
    event.clickCount = clickCount;

    return event;
}

inline eacp::Graphics::MouseEvent
    pointerAt(eacp::Graphics::Point position, double time, bool fromTouch)
{
    return {.pos = position,
            .downPos = position,
            .timestamp = time,
            .fromTouch = fromTouch};
}

inline eacp::Graphics::MouseEvent touchAt(eacp::Graphics::Point position,
                                          double time)
{
    return pointerAt(position, time, true);
}

inline void click(eacp::UI::ComponentHost& host,
                  eacp::Graphics::Point position,
                  int clickCount = 1)
{
    host.mouseDown(mouseAt(position, clickCount));
    host.mouseUp(mouseAt(position, clickCount));
}

// One frame of `content` as the whole of a host of its own, outside any window.
inline eacp::Graphics::Image renderAlone(
    eacp::UI::Component& content,
    float width,
    float height,
    eacp::Graphics::Color background = eacp::Graphics::Color::transparent(),
    float scale = 1.f)
{
    auto host = eacp::UI::ComponentHost {};

    host.setBackgroundColour(background);
    host.setBounds({0.f, 0.f, width, height});
    host.resized();
    host.setRootComponent(content);

    return host.renderToImage(scale);
}

inline eacp::Graphics::KeyEvent keyOf(std::uint16_t code,
                                      const std::string& characters = {})
{
    auto event = eacp::Graphics::KeyEvent {};

    event.keyCode = code;
    event.characters = characters;
    event.charactersIgnoringModifiers = characters;

    return event;
}

inline eacp::GPUWidgets::Path rect(const eacp::Graphics::Rect& bounds)
{
    auto path = eacp::GPUWidgets::Path {};
    path.addRect(bounds);

    return path;
}

// A painter with nowhere to draw, which is all a recording needs.
struct Recorder
{
    explicit Recorder(const eacp::Graphics::Rect& bounds = {0.f, 0.f, 100.f, 50.f})
        : g(list, ramps, text, bounds)
    {
    }

    eacp::UI::DrawList list;
    eacp::UI::GradientRamps ramps;
    eacp::Text::TextRenderer text;
    eacp::UI::Graphics g;
};
