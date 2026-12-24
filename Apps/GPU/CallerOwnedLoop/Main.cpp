#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/GPU/GPU.h>
#include <eacp/Graphics/Window/Window.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace eacp;

namespace
{
constexpr auto defaultFrameCount = 600;
constexpr auto framesPerColorCycle = 120;

Graphics::Color colorForFrame(int index)
{
    const auto phase = 6.2831853f * (float) index / framesPerColorCycle;
    return {0.5f + 0.5f * std::sin(phase), 0.5f + 0.5f * std::cos(phase), 0.5f, 1.f};
}

void logTimings(const char* name, const Time::Samples& samples, double total)
{
    LOG(Strings::format("{}: mean {:.3f} ms, p99 {:.3f} ms, max {:.3f} ms",
                        name,
                        total / samples.size(),
                        samples.percentile(0.99),
                        samples.maximum()));
}
} // namespace

int main(int argc, char* argv[])
{
    const auto frameCount =
        std::max(1, argc > 1 ? std::atoi(argv[1]) : defaultFrameCount);

    auto view = GPU::GPUView {};
    auto options = Graphics::WindowOptions {};
    options.title = "Caller-owned loop";
    auto window = Graphics::Window {view, options};
    window.toFront();

    auto frames = Time::Samples {};
    auto renders = Time::Samples {};
    auto renderTotal = 0.0;
    auto skipped = 0;
    const auto run = Time::Stopwatch {};

    for (auto index = 0; index < frameCount; ++index)
    {
        const auto frameClock = Time::Stopwatch {};
        Threads::getEventLoop().runFor(Time::MS {0});

        const auto renderClock = Time::Stopwatch {};
        const auto rendered = view.renderFrame(
            [index](GPU::Frame& frame)
            {
                auto descriptor = GPU::RenderPassDescriptor {};
                descriptor.clearColor = colorForFrame(index);
                auto pass = frame.beginPass(descriptor);
            });

        const auto renderTime = renderClock.elapsedMilliseconds();
        renders.add(renderTime);
        renderTotal += renderTime;
        frames.add(frameClock.elapsedMilliseconds());

        if (!rendered)
            ++skipped;
    }

    const auto total = run.elapsedMilliseconds();

    LOG(Strings::format("{} frames in {:.1f} ms, {} without a drawable",
                        frameCount,
                        total,
                        skipped));
    logTimings("frame", frames, total);
    logTimings("renderFrame", renders, renderTotal);

    return skipped == 0 ? 0 : 1;
}
