#include "DrawableCopy.h"
#include "TexturePixels.h"

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/Graphics/Window/Window.h>

#include <algorithm>
#include <array>

// The pacing changed and the window resized between frames of a caller-owned
// loop. Skips without a display, unless EACP_REQUIRE_DISPLAY is set.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace PresentPacingWindowTests
{
using namespace DrawableCopy;

namespace
{
constexpr auto stalledFrameMilliseconds = 900.0;

const auto frameColors = std::array {Graphics::Color {1.f, 0.f, 0.f, 1.f},
                                     Graphics::Color {0.f, 1.f, 0.f, 1.f},
                                     Graphics::Color {0.f, 0.f, 1.f, 1.f}};

struct PacedLoop
{
    PacedLoop()
    {
        view.setSampleCount(1);
        view.setReadableDrawable(true);
        window.setContentView(view);
        window.setVisible(true);
    }

    bool renderFrame()
    {
        Threads::getEventLoop().runFor(Time::MS {0});

        const auto clock = Time::Stopwatch {};
        const auto rendered =
            view.renderFrame([this](Frame& frame) { draw(frame); });
        longestFrame = std::max(longestFrame, clock.elapsedMilliseconds());

        return rendered;
    }

    void draw(Frame& frame)
    {
        color = frameColors[(std::size_t) frameIndex++ % frameColors.size()];
        copy = makeCopyTarget(frame);
        clear(frame, color);
        copied = frame.copyDrawable(copy);
        frameWidth = (int) frame.pixelSize().x;
    }

    bool waitForFirstFrame()
    {
        const auto clock = Time::Stopwatch {};

        while (clock.elapsedMilliseconds() < 3000.0)
        {
            if (renderFrame())
                return true;

            Threads::getEventLoop().runFor(Time::MS {5});
        }

        check(!getEnvFlag("EACP_REQUIRE_DISPLAY"), "no frame was ever rendered");
        return false;
    }

    // A stale swapchain may refuse the frame that finds it so.
    void renderFrames(int count)
    {
        auto renderedCount = 0;

        for (auto index = 0; index < count; ++index)
        {
            if (!renderFrame())
                continue;

            ++renderedCount;
            check(copied);
            check(textureHolds(copy, color));
        }

        const auto mostWereRefused = renderedCount < count - 2;

        if (mostWereRefused && isFifoSwapchain())
            fifoStalled = true;

        check(!mostWereRefused || fifoStalled);
    }

    // A headless Weston stops releasing a surface's buffers for seconds at a
    // time once a FIFO swapchain has presented to it.
    bool isFifoSwapchain() const
    {
        return Platform::isLinuxFamily()
               && view.effectivePresentPacing() == PresentPacing::WaitForDisplay;
    }

    void checkEffect(PresentPacing pacing) const
    {
        const auto effect = view.effectivePresentPacing();
        const auto alwaysHonoured =
            pacing == PresentPacing::WaitForDisplay || !Platform::isLinuxFamily();

        if (alwaysHonoured)
            check(effect == pacing);
        else
            check(effect != PresentPacing::PlatformDefault);
    }

    GPUView view;
    Graphics::Window window {{.width = 96, .height = 96}};
    Texture copy {Device::shared(), {}, nullptr};
    Graphics::Color color;
    bool copied = false;
    bool fifoStalled = false;
    int frameIndex = 0;
    int frameWidth = 0;
    double longestFrame = 0.0;
};
} // namespace

auto tPresentPacingToggled =
    test("PresentPacing/changesBetweenFramesKeepEveryPictureRight") = []
{
    if (!hasDevice())
        return;

    auto loop = PacedLoop {};

    if (!loop.waitForFirstFrame())
        return;

    loop.longestFrame = 0.0;

    for (auto round = 0; round < 3; ++round)
    {
        for (auto pacing: {PresentPacing::DontWait, PresentPacing::WaitForDisplay})
        {
            loop.view.setPresentPacing(pacing);
            loop.checkEffect(pacing);
            loop.renderFrames(15);
        }
    }

    check(loop.longestFrame < stalledFrameMilliseconds);
};

auto tPresentPacingResized =
    test("PresentPacing/changesWhileResizingKeepEveryPictureRight") = []
{
    if (!hasDevice())
        return;

    auto loop = PacedLoop {};

    if (!loop.waitForFirstFrame())
        return;

    const auto widthBefore = loop.frameWidth;

    for (auto step = 1; step <= 12; ++step)
    {
        const auto side = 160.f + 8.f * (float) step;

        loop.view.setPresentPacing(step % 2 == 0 ? PresentPacing::WaitForDisplay
                                                 : PresentPacing::DontWait);
        loop.window.setSize({side, side});
        loop.renderFrames(4);
    }

    check(loop.frameWidth > widthBefore);
};
} // namespace PresentPacingWindowTests
