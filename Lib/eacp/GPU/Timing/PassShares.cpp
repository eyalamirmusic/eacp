#include "PassShares.h"
#include "GpuTimestamps.h"

#include <algorithm>

namespace eacp::GPU
{
void PassActivity::add(double begin, double end)
{
    if (end >= begin && count < intervals.size())
        intervals[count++] = {begin, end};
}

namespace
{
constexpr auto maxSharedPasses = GpuTimestamps::maxTimedPasses;

struct PassShareEdge
{
    double time = 0.0;
    int pass = 0;
    int step = 0;
};
} // namespace

void sharePassTimes(const PassActivity* activity,
                    int passCount,
                    double* shares,
                    double* spans)
{
    Array<PassShareEdge, maxSharedPasses * 4> edges;
    Array<int, maxSharedPasses> inFlight;

    auto edgeCount = 0;

    for (auto pass = 0; pass < passCount; ++pass)
    {
        const auto& own = activity[pass];

        shares[pass] = 0.0;
        spans[pass] = 0.0;
        inFlight[pass] = 0;

        if (own.count == 0)
            continue;

        auto first = own.intervals[0].begin;
        auto last = own.intervals[0].end;

        for (auto index = 0; index < own.count; ++index)
        {
            const auto& interval = own.intervals[index];

            first = std::min(first, interval.begin);
            last = std::max(last, interval.end);

            edges[edgeCount++] = {interval.begin, pass, 1};
            edges[edgeCount++] = {interval.end, pass, -1};
        }

        spans[pass] = last - first;
    }

    std::sort(edges.begin(),
              edges.begin() + edgeCount,
              [](const PassShareEdge& a, const PassShareEdge& b)
              { return a.time < b.time || (a.time == b.time && a.step > b.step); });

    // Counted per pass rather than per interval, so a pass whose two stages
    // overlap is still one pass sharing the piece and not two.
    auto running = 0;

    for (auto index = 0; index < edgeCount; ++index)
    {
        if (index > 0 && running > 0)
        {
            const auto piece = (edges[index].time - edges[index - 1].time) / running;

            for (auto pass = 0; pass < passCount; ++pass)
                if (inFlight[pass] > 0)
                    shares[pass] += piece;
        }

        const auto& edge = edges[index];
        const auto before = inFlight[edge.pass];

        inFlight[edge.pass] += edge.step;

        if (before == 0 && inFlight[edge.pass] > 0)
            ++running;
        else if (before > 0 && inFlight[edge.pass] == 0)
            --running;
    }
}
} // namespace eacp::GPU
