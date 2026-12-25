#pragma once

#include "DispatchGroups.h"
#include "PreparedCompute.h"

namespace eacp::GPU
{
// What a backend records. Alive only while makeNative runs.
struct PreparedCompute::Capture
{
    const ComputePipeline* pipeline = nullptr;
    DispatchGroups groups;

    // By slot, clamped to their buffers; a slot the kernel leaves out is invalid.
    Array<BufferRange, maxBuffers> buffers {};
};
} // namespace eacp::GPU
