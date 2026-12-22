#include "CommandBufferCommon.h"

// The loop an app runs behind its loading screen, on every backend: render
// inside a Scope until nothing is pending, then render for real. Where
// pipelines are only built synchronously the Scope changes nothing. What only
// the web does is in AsyncPipelineTests-Web.cpp.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace AsyncPipelineTests
{
namespace
{
constexpr auto elementCount = 64;

Vector<float> dispatchRamp(Device& device, HalfRampKernel& kernel)
{
    auto values = Vector<float> {};
    values.resize(elementCount);

    auto output = device.makeBuffer(values);
    kernel.prepare(device);
    kernel.output = output;

    auto commands = device.makeCommandBuffer();
    commands.beginCompute().dispatch(kernel, elementCount);
    commands.commit();
    output.read(values.data(), output.size());
    return values;
}

bool isHalfRamp(const Vector<float>& values)
{
    for (auto i = 0; i < elementCount; ++i)
        if (values[i] != (float) i * 0.5f)
            return false;

    return true;
}
} // namespace

auto tLoadingLoop = test("AsyncPipelines/aLoadingLoopLeavesNothingToBuild") = []
{
    if (!hasDevice())
        return;

    auto device = Device {};
    const auto canBuildAsync = AsyncPipelines::isSupported();

    {
        auto throwaway = HalfRampKernel {};
        auto scope = AsyncPipelines::Scope {device};
        const auto drawsAtOnce = isHalfRamp(dispatchRamp(device, throwaway));

        check(throwaway.isValid());
        check(drawsAtOnce == !canBuildAsync);
    }

    const auto settled = Threads::runEventLoopUntil(
        [&] { return AsyncPipelines::stats(device).pending() == 0; },
        Time::MS {10000});
    check(settled, "the pipeline is still pending");

    const auto loaded = AsyncPipelines::stats(device);
    check(loaded.requested == (canBuildAsync ? 1 : 0));
    check(loaded.ready == loaded.requested);
    check(loaded.failed == 0);

    auto kernel = HalfRampKernel {};
    check(isHalfRamp(dispatchRamp(device, kernel)));
    check(AsyncPipelines::stats(device).requested == loaded.requested);
};
} // namespace AsyncPipelineTests
