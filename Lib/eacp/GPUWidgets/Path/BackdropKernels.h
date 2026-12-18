#pragma once

#include "CoverageKernel.h"

namespace eacp::GPUWidgets
{
// Sums each pixel row's cells left to right, in place.
struct BackdropScanKernel final : PathIndexedKernel
{
    BackdropScanKernel();

    void define() override;

    GPU::Uniform<GPU::AtomicBuffer> cells;

    EACP_SHADER(records, cells, pathStarts, pathCount)
};
} // namespace eacp::GPUWidgets
