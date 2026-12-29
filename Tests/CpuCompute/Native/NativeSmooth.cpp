#include "NativeSmooth.h"

#include <eacp/GPU/CpuCompute/NativeKernelSupport.h>

namespace CpuComputeTests
{
using namespace eacp::GPU::CpuCompute;
using namespace eacp::GPU::CpuCompute::Native;

void nativeSmooth(const NativeDispatch& dispatch, NativeGroupRange groups)
{
    constexpr auto groupWidth = Word {64};

    auto input = dispatch.slots[0];
    auto output = dispatch.slots[1];

    auto length = uniformUInt(dispatch, 0);
    auto lengthDivisor = uniformDivisor(dispatch, 0);
    auto one = U32::broadcast(1u);
    auto three = F32::broadcast(3.0f);

    while (groups.begin < groups.end)
    {
        auto threads = takeThreadRow(groups, dispatch, groupWidth);

        forEachRegister(threads.begin,
                        threads.end,
                        [&](Word thread, Word activeLanes)
                        {
                            auto threadLanes = U32::laneIndices(thread);

                            auto pastPrevious = threadLanes + length;
                            auto unwrappedPrevious = pastPrevious - one;
                            auto previousIndex = unwrappedPrevious % lengthDivisor;
                            auto previous = gatherLanes(input, previousIndex);
                            auto unwrappedNext = threadLanes + one;
                            auto nextIndex = unwrappedNext % lengthDivisor;
                            auto next = gatherLanes(input, nextIndex);
                            auto current = loadLanes(input, thread);
                            auto leadingSum = previous + current;
                            auto sum = leadingSum + next;
                            auto mean = sum / three;

                            storeLanes(output, thread, mean, activeLanes);
                        });
    }
}
} // namespace CpuComputeTests
