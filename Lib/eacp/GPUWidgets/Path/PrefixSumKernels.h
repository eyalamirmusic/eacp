#pragma once

#include "../Common.h"

#include <eacp/GPU/Codegen/Codegen.h>

namespace eacp::GPUWidgets
{
// Scans each group's perGroup elements and zeroes the counts it reads.
struct ScanBlockKernel final : GPU::ComputeProgram
{
    static constexpr int lanes = GPU::ComputeProgram::groupWidth;
    static constexpr int perLane = 16;
    static constexpr int perGroup = lanes * perLane;

    ScanBlockKernel();

    void define() override;

    GPU::Uniform<GPU::AtomicBuffer> counts;
    GPU::Uniform<GPU::AtomicBuffer> offsets;
    GPU::Uniform<GPU::AtomicBuffer> groupTotals;

    // Dispatch whole groups; this bounds the reads and writes.
    GPU::Uniform<GPU::UInt> elementCount;

    EACP_SHADER(counts, offsets, groupTotals, elementCount)
};

// Adds each group's scanned total back onto its elements.
struct ScanAddKernel final : GPU::ComputeProgram
{
    ScanAddKernel();

    void define() override;

    GPU::Uniform<GPU::AtomicBuffer> offsets;
    GPU::Uniform<GPU::AtomicBuffer> groupOffsets;

    EACP_SHADER(offsets, groupOffsets)
};
} // namespace eacp::GPUWidgets
