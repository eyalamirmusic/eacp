#include "TimestampQueries.h"
#include "PassShares.h"

namespace eacp::GPU::TimestampQueries
{
bool wroteNone(const std::uint64_t* ticks)
{
    return ticks[frameStart] == 0 && ticks[frameEnd] == 0;
}

double resolve(const std::uint64_t* ticks,
               int passCount,
               double millisecondsPerTick,
               PassActivity* activity)
{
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
