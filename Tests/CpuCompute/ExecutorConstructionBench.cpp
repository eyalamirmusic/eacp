#include "StreamKernels.h"

#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/GPU/CpuCompute/CpuCompute.h>
#include <eacp/GPU/CpuCompute/NativeKernelEmitter.h>
#include <eacp/GPU/CpuCompute/NativeKernelRegistry.h>

#if EACP_BENCH_PATHS
#include <eacp/GPUWidgets/GPUWidgets.h>
#include <eacp/GPUWidgets/Path/BinKernels.h>
#endif

#include <string_view>

// What constructing an Executor costs with no native kernel registered, which is
// how this executable starts, and with one registered for the kernel.

using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CpuCompute;

namespace
{
constexpr auto constructionCount = 2000;

void runNothing(const NativeDispatch&, NativeGroupRange) {}

double medianConstructionMicroseconds(ComputeKernel& kernel, bool expectsNative)
{
    auto samples = Time::Samples {};

    for (auto made = 0; made < constructionCount; ++made)
    {
        auto stopwatch = Time::Stopwatch {};
        auto executor = Executor {kernel};
        samples.add(stopwatch.elapsedMilliseconds());

        if (executor.usesNativeKernel() != expectsNative)
            Console::print("  !! the executor bound the wrong kernel");
    }

    return samples.median() * 1000.0;
}

void benchConstruction(std::string_view name, ComputeKernel& kernel)
{
    auto identity = identifyNativeKernel(kernel.graph(), Plan {kernel.graph()});

    if (!identity)
    {
        Console::print(Strings::format("  {:<12} has no native kernel", name));
        return;
    }

    auto withNone = medianConstructionMicroseconds(kernel, false);
    auto registration = NativeKernelRegistration {*identity, runNothing};
    auto withOne = medianConstructionMicroseconds(kernel, true);

    Console::print(
        Strings::format("  {:<12} | {:>9.1f} us empty | {:>9.1f} us registered",
                        name,
                        withNone,
                        withOne));
}
} // namespace

int main()
{
    Console::print("Executor construction, median:");

    auto crossfade = CpuComputeTests::CrossfadeKernel {};
    benchConstruction("Crossfade", crossfade);

#if EACP_BENCH_PATHS
    auto binning = GPUWidgets::BinKernel {};
    benchConstruction("BinKernel", binning);
#endif

    return 0;
}
