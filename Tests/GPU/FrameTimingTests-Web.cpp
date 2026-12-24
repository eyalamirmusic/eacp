#include "Common.h"

#include <eacp/GPU/WebGPU/WebGPUContext.h>

#include <string>

// Pass timings where nothing waits for the GPU, as in an animation frame: the
// numbers come back on a later turn, and a frame that finds every readback in
// flight goes untimed.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace FrameTimingTestsWeb
{
namespace
{
constexpr auto targetSize = 256;

Texture makeTarget(Device& device)
{
    auto descriptor = TextureDescriptor {.width = targetSize,
                                         .height = targetSize,
                                         .format = TextureFormat::BGRA8Unorm,
                                         .renderTarget = true};
    return device.makeTexture(descriptor);
}

void drawFrame(Device& device, const Texture& target, bool flushes = false)
{
    auto frame = Frame {device, OffscreenTarget {target.nativeTexture()}};

    {
        auto pass = frame.beginPass({.label = "render"});
    }

    if (flushes)
        frame.flush();

    auto pass = frame.beginCompute("compute");
}

bool canTime(Device& device)
{
    return getWebGPUContext(device).hasFeature(wgpu::FeatureName::TimestampQuery);
}

void letReadbacksAnswer(Device& device)
{
    getWebGPUContext(device).waitIdle();
}
} // namespace

auto tSupportFollowsTheFeature =
    test("FrameTimingWeb/supportFollowsTheDevicesFeature") = []
{
    auto device = Device {};

    if (!device.isValid())
        return;

    const auto target = makeTarget(device);
    drawFrame(device, target);

    LOG("timestamp-query: ", canTime(device) ? "present" : "absent");
    check(device.supportsPassTimings() == canTime(device));
};

auto tFullRingSkipsFrames =
    test("FrameTimingWeb/aFrameWithNoFreeReadbackIsNotTimed") = []
{
    auto device = Device {};

    if (!device.isValid() || !canTime(device))
        return;

    const auto target = makeTarget(device);
    constexpr auto frames = GpuTimestamps::slotCount * 3;

    for (auto index = 0; index < frames; ++index)
    {
        drawFrame(device, target);
        check(device.lastFrameTimings().frameIndex == 0,
              "a frame waited for its timings");
    }

    letReadbacksAnswer(device);
    drawFrame(device, target);

    const auto lastTimed = device.lastFrameTimings().frameIndex;
    check(lastTimed > 0 && lastTimed <= GpuTimestamps::slotCount);
    check(device.lastFrameTimings().passes.size() == 2);

    const auto resumed = device.frameIndex();
    letReadbacksAnswer(device);
    drawFrame(device, target);
    check(device.lastFrameTimings().frameIndex == resumed);
};

auto tFlushedFrame = test("FrameTimingWeb/aFlushedFrameIsTimedWhole") = []
{
    auto device = Device {};

    if (!device.isValid() || !canTime(device))
        return;

    const auto target = makeTarget(device);
    drawFrame(device, target, true);
    letReadbacksAnswer(device);
    drawFrame(device, target);

    const auto& timings = device.lastFrameTimings();
    check(timings.passes.size() == 2);

    if (timings.passes.size() != 2)
        return;

    check(timings.passes[0].label == "render");
    check(timings.passes[1].label == "compute");
    check(timings.milliseconds >= 0.0 && timings.milliseconds < 1000.0);
};
} // namespace FrameTimingTestsWeb
