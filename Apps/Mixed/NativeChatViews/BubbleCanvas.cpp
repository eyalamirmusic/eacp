#include "BubbleCanvas.h"

#include <algorithm>

namespace NativeChatViews
{
namespace
{
constexpr QuadCorner fullQuad[] = {
    {{-1.f, -1.f}},
    {{1.f, -1.f}},
    {{-1.f, 1.f}},
    {{1.f, -1.f}},
    {{1.f, 1.f}},
    {{-1.f, 1.f}},
};

constexpr float rippleSeconds = 0.9f;
constexpr float rippleRadius = 70.f;
constexpr float hoverRadius = 14.f;
constexpr float wheelLinePoints = 40.f;

CircleInstance disc(Graphics::Point centre, float radius, Graphics::Color colour)
{
    return {{centre.x, centre.y},
            {radius * 0.5f, radius * 0.5f},
            {colour.r, colour.g, colour.b, colour.a}};
}

CircleInstance ring(Graphics::Point centre,
                    float radius,
                    float halfWidth,
                    Graphics::Color colour)
{
    return {{centre.x, centre.y},
            {radius, halfWidth},
            {colour.r, colour.g, colour.b, colour.a}};
}

Maths::Vec2 vec(Graphics::Point point)
{
    return {point.x, point.y};
}
} // namespace

void SlotBackground::define()
{
    auto corner = vertexInput(&QuadCorner::position);
    setPosition(float4(corner, 0.f, 1.f));

    auto across = varying(corner) * float2(constant(0.5f), constant(-0.5f)) + 0.5f;
    auto point = across * viewSize + offset;
    auto uv = point / slotSize;

    auto wave = sin(uv.x() * 5.f + time * 0.9f) * sin(uv.y() * 3.f - time * 0.6f);
    auto blend = clamp(uv.x() * 0.6f + uv.y() * 0.4f + wave * 0.2f, 0.f, 1.f);

    auto deep = float3(constant(0.07f), constant(0.10f), constant(0.22f));
    auto violet = float3(constant(0.32f), constant(0.16f), constant(0.45f));

    auto cell = (fract(point / 16.f) - 0.5f) * 16.f;
    auto dots = 1.f - smoothstep(0.8f, 1.8f, length(cell));

    setFragment(float4(mix(deep, violet, blend) + dots * 0.07f, 1.f));
}

void SlotCircles::define()
{
    auto corner = vertexInput(&QuadCorner::position);
    auto centre = instanceInput(&CircleInstance::centre, 1);
    auto band = instanceInput(&CircleInstance::band, 1);
    auto colour = instanceInput(&CircleInstance::colour, 1);

    auto reach = band.x() + band.y() + 2.f;
    auto local = centre + corner * reach - offset;

    setPosition(float4(local.x() / viewSize.x() * 2.f - 1.f,
                       1.f - local.y() / viewSize.y() * 2.f,
                       0.f,
                       1.f));

    auto distance = length(varying(corner)) * varying(reach);
    auto fromBand = abs(distance - varying(band.x()));
    auto halfWidth = varying(band.y());
    auto coverage = 1.f - smoothstep(halfWidth - 0.75f, halfWidth + 0.25f, fromBand);

    auto tint = varying(colour);
    setFragment(float4(tint.xyz(), tint.w() * coverage));
}

BubbleCanvas::BubbleCanvas()
{
    setHandlesMouseEvents(true);
    setVisible(false);

    background.setVertices(fullQuad);
    circles.setVertices(fullQuad);
    background.prepare(sampleCount());
    circles.prepare(sampleCount(),
                    false,
                    GPU::PrimitiveTopology::Triangles,
                    GPU::BlendMode::AlphaBlend);

    setContinuous(true);
}

void BubbleCanvas::place(const Graphics::Rect& slot, const Graphics::Rect& clip)
{
    slotBounds = slot;
    auto visible = slot.intersection(clip);

    if (visible.w < 1.f || visible.h < 1.f)
    {
        setVisible(false);
        return;
    }

    visibleOffset = {visible.x - slot.x, visible.y - slot.y};
    setBounds(visible);
    setVisible(true);
}

Graphics::Point BubbleCanvas::toSlot(Graphics::Point local) const
{
    return {local.x + visibleOffset.x, local.y + visibleOffset.y};
}

void BubbleCanvas::followPointer()
{
    if (!hovering)
        return;

    auto local = getMousePosition();

    if (!getLocalBounds().contains(local))
    {
        hovering = false;
        return;
    }

    hover = toSlot(local);
}

void BubbleCanvas::update(Threads::FrameTime frameTime)
{
    auto delta = static_cast<float>(frameTime.delta);
    time += delta;

    for (auto& ripple: ripples)
        ripple.age += delta;

    ripples.eraseIf([](const Ripple& ripple)
                    { return ripple.age >= rippleSeconds; });

    followPointer();
}

void BubbleCanvas::addHoverCircles()
{
    if (!hovering)
        return;

    instances.add(disc(hover, hoverRadius * 2.2f, {1.f, 1.f, 1.f, 0.12f}));
    instances.add(disc(hover, hoverRadius, {1.f, 0.85f, 0.35f, 0.95f}));
}

void BubbleCanvas::addRippleCircles()
{
    for (auto& ripple: ripples)
    {
        auto progress = ripple.age / rippleSeconds;
        auto fade = 1.f - progress;

        instances.add(ring(ripple.centre,
                           4.f + progress * rippleRadius,
                           1.f + 3.f * fade,
                           {0.45f, 0.85f, 1.f, fade}));
    }
}

void BubbleCanvas::render(GPU::Frame& frame)
{
    auto viewSize = vec(frame.logicalSize());
    auto offset = vec(visibleOffset);

    background.viewSize = viewSize;
    background.offset = offset;
    background.slotSize =
        Maths::Vec2 {std::max(slotBounds.w, 1.f), std::max(slotBounds.h, 1.f)};
    background.time = time;

    auto pass = frame.beginPass({Graphics::Color {0.f, 0.f, 0.f}});
    pass.draw(background);

    instances.clear();
    addRippleCircles();
    addHoverCircles();

    if (instances.empty())
        return;

    circles.viewSize = viewSize;
    circles.offset = offset;
    circles.setInstances(1, instances.data(), instances.size());
    pass.drawInstanced(circles, instances.size());
}

void BubbleCanvas::mouseDown(const Graphics::MouseEvent& event)
{
    ripples.add(Ripple {toSlot(event.pos), 0.f});
}

void BubbleCanvas::mouseMoved(const Graphics::MouseEvent& event)
{
    hovering = true;
    hover = toSlot(event.pos);
}

void BubbleCanvas::mouseDragged(const Graphics::MouseEvent& event)
{
    mouseMoved(event);
}

void BubbleCanvas::mouseEntered(const Graphics::MouseEvent& event)
{
    mouseMoved(event);
}

void BubbleCanvas::mouseExited(const Graphics::MouseEvent&)
{
    hovering = false;
}

void BubbleCanvas::mouseWheel(const Graphics::MouseEvent& event)
{
    auto scale = event.preciseScrolling ? 1.f : wheelLinePoints;
    onWheel({-event.delta.x * scale, -event.delta.y * scale});
}
} // namespace NativeChatViews
