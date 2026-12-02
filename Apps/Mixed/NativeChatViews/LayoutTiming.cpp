#include "LayoutTiming.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numeric>

namespace NativeChatViews
{
namespace
{
constexpr double summaryIntervalMs = 2000.0;

double percentile(const Vector<double>& sorted, double fraction)
{
    auto index = static_cast<int>(std::lround(fraction * (sorted.size() - 1)));
    return sorted[index];
}
} // namespace

double wallClockMs()
{
    using namespace std::chrono;
    return duration<double, std::milli>(system_clock::now().time_since_epoch())
        .count();
}

void LayoutTiming::record(double sentMs)
{
    auto now = wallClockMs();
    delays.add(now - sentMs);

    if (lastSummaryMs == 0.0)
        lastSummaryMs = now;

    if (periodic && now - lastSummaryMs >= summaryIntervalMs)
        printSummary("layout delay");
}

void LayoutTiming::printSummary(const char* label)
{
    lastSummaryMs = wallClockMs();

    if (delays.empty())
        return;

    auto sorted = delays;
    std::sort(sorted.begin(), sorted.end());
    auto mean = std::accumulate(sorted.begin(), sorted.end(), 0.0) / sorted.size();

    std::printf("%s: n=%d mean=%.2fms p50=%.2fms p95=%.2fms max=%.2fms\n",
                label,
                sorted.size(),
                mean,
                percentile(sorted, 0.5),
                percentile(sorted, 0.95),
                sorted.back());
    std::fflush(stdout);
    delays.clear();
}
} // namespace NativeChatViews
