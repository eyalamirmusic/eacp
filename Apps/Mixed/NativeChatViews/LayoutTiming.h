#pragma once

#include <eacp/Core/Utils/Containers.h>

namespace NativeChatViews
{
using namespace eacp;

// Milliseconds since the Unix epoch with sub-millisecond precision: the clock
// the page stamps its reports with (performance.timeOrigin + performance.now()).
double wallClockMs();

// The delay from the page making a layout report to the canvases being given
// their new bounds, summarised as count, mean, p50, p95 and max at most every
// two seconds while reports keep arriving, and once more on request.
class LayoutTiming
{
public:
    void record(double sentMs);
    void printSummary(const char* label);

    bool periodic = true;

private:
    Vector<double> delays;
    double lastSummaryMs = 0.0;
};
} // namespace NativeChatViews
