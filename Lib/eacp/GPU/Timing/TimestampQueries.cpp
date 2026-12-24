#include "TimestampQueries.h"
#include "PassShares.h"

#include <algorithm>
#include <cassert>

namespace eacp::GPU::TimestampQueries
{
namespace
{
bool holdsSlot(Span<const std::uint64_t> ticks)
{
    assert(ticks.size() >= perSlot);
    return ticks.size() >= perSlot;
}
} // namespace

void spanFrameOverPasses(Span<std::uint64_t> ticks,
                         int passCount,
                         std::uint64_t earliest)
{
    if (!holdsSlot(ticks))
        return;

    passCount = std::min(passCount, GpuTimestamps::maxTimedPasses);

    const auto isOrdered = [&](int pass)
    {
        const auto start = ticks[passStart(pass)];
        return start != 0 && start >= earliest && ticks[passEnd(pass)] >= start;
    };

    auto last = std::uint64_t {0};

    for (auto pass = 0; pass < passCount; ++pass)
        if (isOrdered(pass))
            last = std::max(last, ticks[passEnd(pass)]);

    const auto longestAgo =
        last > maxFrameNanoseconds ? last - maxFrameNanoseconds : 0;
    auto first = last;

    for (auto pass = 0; pass < passCount; ++pass)
    {
        auto& start = ticks[passStart(pass)];
        auto& end = ticks[passEnd(pass)];

        if (isOrdered(pass) && start >= longestAgo)
        {
            first = std::min(first, start);
            continue;
        }

        start = 0;
        end = 0;
    }

    ticks[frameStart] = first;
    ticks[frameEnd] = last;
}

bool wroteNone(Span<const std::uint64_t> ticks)
{
    if (!holdsSlot(ticks))
        return true;

    return ticks[frameStart] == 0 && ticks[frameEnd] == 0;
}

double resolve(Span<const std::uint64_t> ticks,
               int passCount,
               double millisecondsPerTick,
               PassActivity* activity)
{
    assert(passCount <= GpuTimestamps::maxTimedPasses);

    if (!holdsSlot(ticks))
        return 0.0;

    passCount = std::min(passCount, GpuTimestamps::maxTimedPasses);

    const auto toMilliseconds =
        [millisecondsPerTick](std::uint64_t start, std::uint64_t end)
    {
        if (end <= start)
            return 0.0;

        return static_cast<double>(end - start) * millisecondsPerTick;
    };

    const auto origin = ticks[frameStart];

    for (auto pass = 0; pass < passCount; ++pass)
    {
        const auto start = ticks[passStart(pass)];
        const auto end = ticks[passEnd(pass)];

        if (start != 0 && end > start)
            activity[pass].add(toMilliseconds(origin, start),
                               toMilliseconds(origin, end));
    }

    return toMilliseconds(origin, ticks[frameEnd]);
}
} // namespace eacp::GPU::TimestampQueries
