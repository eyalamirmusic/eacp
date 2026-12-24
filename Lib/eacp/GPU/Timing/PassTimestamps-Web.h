#pragma once

#include "TimestampQueries.h"

#include <webgpu/webgpu_cpp.h>

namespace eacp::GPU
{
// Has the pass `descriptor` opens write its start and end into `samples`, the
// timer's nativeSamples(). The descriptor points at this, so it must outlive the
// pass's beginning.
class WebGPUPassTimestamps
{
public:
    // A negative pass, or null samples, leaves the pass untimed.
    template <typename Descriptor>
    void attach(Descriptor& descriptor, void* samples, int pass)
    {
        if (samples == nullptr || pass < 0)
            return;

        writes.querySet = wgpu::QuerySet {static_cast<WGPUQuerySet>(samples)};
        writes.beginningOfPassWriteIndex =
            static_cast<std::uint32_t>(TimestampQueries::passStart(pass));
        writes.endOfPassWriteIndex =
            static_cast<std::uint32_t>(TimestampQueries::passEnd(pass));
        descriptor.timestampWrites = &writes;
    }

private:
    wgpu::PassTimestampWrites writes;
};
} // namespace eacp::GPU
