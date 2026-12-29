#include "NativeCrossfade.h"

#include <eacp/GPU/CpuCompute/NativeKernelSupport.h>

namespace CpuComputeTests
{
using namespace eacp::GPU::CpuCompute;
using namespace eacp::GPU::CpuCompute::Native;

void nativeCrossfade(const NativeDispatch& dispatch, NativeGroupRange groups)
{
    constexpr auto groupWidth = Word {64};

    auto toneA = dispatch.slots[0];
    auto toneB = dispatch.slots[1];
    auto output = dispatch.slots[2];

    auto blend = uniformFloat(dispatch, 0);
    auto gain = uniformFloat(dispatch, 1);
    auto one = F32::broadcast(1.0f);

    while (groups.begin < groups.end)
    {
        auto threads = takeThreadRow(groups, dispatch, groupWidth);

        forEachRegister(threads.begin,
                        threads.end,
                        [&](Word thread, Word activeLanes)
                        {
                            auto toneAValue = loadLanes(toneA, thread);
                            auto toneBValue = loadLanes(toneB, thread);
                            auto mixed =
                                toneAValue + (toneBValue - toneAValue) * blend;
                            auto magnitude = F32::abs(mixed);
                            auto divisor = magnitude + one;
                            auto shaped = mixed / divisor;
                            auto result = shaped * gain;

                            storeLanes(output, thread, result, activeLanes);
                        });
    }
}
} // namespace CpuComputeTests
