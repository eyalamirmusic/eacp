#pragma once

#include <eacp/Core/Utils/Containers.h>

namespace eacp::GPU
{
// When one timed pass had work in flight, as up to two intervals in milliseconds
// from an origin the frame's passes share: a Metal render pass's vertex and
// fragment stages, otherwise one.
struct PassActivity
{
    struct Interval
    {
        double begin = 0.0;
        double end = 0.0;
    };

    void add(double begin, double end);

    Array<Interval, 2> intervals;
    int count = 0;
};

// Each pass's share of the frame, overlaps split evenly, and its span, for at
// most GpuTimestamps::maxTimedPasses passes.
void sharePassTimes(const PassActivity* activity,
                    int passCount,
                    double* shares,
                    double* spans);
} // namespace eacp::GPU
