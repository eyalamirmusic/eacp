#pragma once

#include <eacp/GPU/GPU.h>

#include <functional>

namespace NativeChatViews
{
using namespace eacp;

struct QuadCorner
{
    float position[2];
};

// One disc or ring: everything within band[1] of distance band[0] from the
// centre is covered, so a disc of radius r is the band {r / 2, r / 2}.
struct CircleInstance
{
    float centre[2];
    float band[2];
    float colour[4];
};

// The canvas is drawn in the coordinates of the whole slot, of which the view
// covers only the visible part: offset is where that part starts in the slot,
// viewSize how big it is.
struct SlotBackground final : GPU::ShaderProgram
{
    SlotBackground() { compile(); }

    void define() override;

    GPU::Uniform<GPU::Float2> viewSize;
    GPU::Uniform<GPU::Float2> offset;
    GPU::Uniform<GPU::Float2> slotSize;
    GPU::Uniform<GPU::Float> time;

    EACP_SHADER(viewSize, offset, slotSize, time)
};

struct SlotCircles final : GPU::ShaderProgram
{
    SlotCircles() { compile(); }

    void define() override;

    GPU::Uniform<GPU::Float2> viewSize;
    GPU::Uniform<GPU::Float2> offset;

    EACP_SHADER(viewSize, offset)
};

// A native GPU canvas glued to one placeholder in the page. The page's
// placeholder rect and the list's visible rect come in together; the view is
// sized to their intersection and draws the slot shifted by the cut-off part,
// so a slot half under the header is clipped rather than drawn over it.
struct BubbleCanvas final : GPU::GPUView
{
    BubbleCanvas();

    void place(const Graphics::Rect& slot, const Graphics::Rect& clip);

    void update(Threads::FrameTime time) override;
    void render(GPU::Frame& frame) override;

    void mouseDown(const Graphics::MouseEvent& event) override;
    void mouseMoved(const Graphics::MouseEvent& event) override;
    void mouseDragged(const Graphics::MouseEvent& event) override;
    void mouseEntered(const Graphics::MouseEvent& event) override;
    void mouseExited(const Graphics::MouseEvent& event) override;
    void mouseWheel(const Graphics::MouseEvent& event) override;

    std::function<void(Graphics::Point)> onWheel = [](Graphics::Point) {};

private:
    struct Ripple
    {
        Graphics::Point centre;
        float age = 0.f;
    };

    Graphics::Point toSlot(Graphics::Point local) const;
    void followPointer();
    void addHoverCircles();
    void addRippleCircles();

    SlotBackground background;
    SlotCircles circles;

    Graphics::Rect slotBounds;
    Graphics::Point visibleOffset;
    Graphics::Point hover;
    bool hovering = false;
    float time = 0.f;
    Vector<Ripple> ripples;
    Vector<CircleInstance> instances;
};
} // namespace NativeChatViews
