#include "DrawableCopy.h"
#include "TexturePixels.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/Graphics/Window/Window.h>

#include <array>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace CallerOwnedLoopTests
{
using namespace DrawableCopy;

auto tCallerOwnedLoop =
    test("CallerOwnedLoop/everyPumpedFrameRendersWithoutStalling") = []
{
    if (!hasDevice())
        return;

    constexpr auto frameCount = 30;
    constexpr auto scheduleTimeoutMilliseconds = 100.0;
    const auto colors = std::array {Graphics::Color {1.f, 0.f, 0.f, 1.f},
                                    Graphics::Color {0.f, 1.f, 0.f, 1.f},
                                    Graphics::Color {0.f, 0.f, 1.f, 1.f}};

    auto view = GPUView {};
    view.setReadableDrawable(true);
    auto window = Graphics::Window {view, {.width = 64, .height = 64}};

    auto renders = Time::Samples {};

    for (auto index = 0; index < frameCount; ++index)
    {
        Threads::getEventLoop().runFor(Time::MS {0});

        const auto& color = colors[(std::size_t) index % colors.size()];
        auto copy = Texture {Device::shared(), {}, nullptr};
        const auto clock = Time::Stopwatch {};

        const auto rendered = view.renderFrame(
            [&](Frame& frame)
            {
                copy = makeCopyTarget(frame);
                clear(frame, color);
                check(frame.copyDrawable(copy));
            });

        renders.add(clock.elapsedMilliseconds());

        check(rendered);

        if (!rendered)
            return;

        check(textureHolds(copy, color));
    }

    check(renders.median() < scheduleTimeoutMilliseconds);
};
} // namespace CallerOwnedLoopTests
