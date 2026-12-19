#include "PrefixSumKernels.h"

namespace eacp::GPUWidgets
{
ScanBlockKernel::ScanBlockKernel()
{
    compile();
}

void ScanBlockKernel::define()
{
    auto lane = localId();
    auto base = var(groupId() * (unsigned) perGroup + lane * (unsigned) perLane);

    auto mine = var(0u);

    auto clampedToCounts = [&](auto at) { return min(at, elementCount - 1u); };

    for (auto i = 0; i < perLane; ++i)
    {
        auto at = base.get() + (unsigned) i;
        ifThen(at < elementCount, [&] { mine += counts.load(clampedToCounts(at)); });
    }

    auto subtotals = shared<GPU::UInt>(lanes);
    write(subtotals, lane, mine.get());
    barrier();

    for (auto step = 1; step < lanes; step <<= 1)
    {
        auto carried = var(0u);

        ifThen(
            lane >= (unsigned) step,
            [&]
            { carried = subtotals[max(lane, (unsigned) step) - (unsigned) step]; });

        barrier();
        write(subtotals, lane, subtotals[lane] + carried.get());
        barrier();
    }

    auto running = var(subtotals[lane] - mine.get());

    for (auto i = 0; i < perLane; ++i)
    {
        auto at = base.get() + (unsigned) i;

        ifThen(at < elementCount,
               [&]
               {
                   auto value = counts.load(clampedToCounts(at));
                   write(offsets, at, running.get());
                   running += value;
                   write(counts, at, 0u);
               });
    }

    ifThen(lane == (unsigned) (lanes - 1),
           [&]
           { write(groupTotals, groupId(), subtotals[(unsigned) (lanes - 1)]); });
}

ScanAddKernel::ScanAddKernel()
{
    compile();
}

void ScanAddKernel::define()
{
    auto at = threadId();
    auto group = at / (unsigned) ScanBlockKernel::perGroup;

    write(offsets, at, offsets.load(at) + groupOffsets.load(group));
}
} // namespace eacp::GPUWidgets
