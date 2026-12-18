#pragma once

#include "CoverageKernel.h"

namespace eacp::GPUWidgets
{
// Dispatched twice per batch: countMode, then fillMode after the prefix sum.
struct BinKernel final : PathIndexedKernel
{
    static constexpr unsigned countMode = 0;
    static constexpr unsigned fillMode = 1;

    BinKernel();

    void define() override;

    // (x0, y0, x1, y1) per segment, every path end to end, in coverage pixels.
    GPU::Uniform<GPU::InputBuffer> segments;

    GPU::Uniform<GPU::AtomicBuffer> cells;
    GPU::Uniform<GPU::AtomicBuffer> tileCounts;

    // Used only in fillMode.
    GPU::Uniform<GPU::AtomicBuffer> tileOffsets;
    GPU::Uniform<GPU::OutputBuffer> tileSegments;

    GPU::Uniform<GPU::UInt> mode;

    GPU::Uniform<GPU::UInt> entryCapacity;

    EACP_SHADER(segments,
                records,
                pathStarts,
                cells,
                tileCounts,
                tileOffsets,
                tileSegments,
                mode,
                entryCapacity,
                pathCount)

private:
    static constexpr float tileEdge = (float) tileSize;

    static GPU::Int tileOf(const GPU::Float& coordinate);
    static GPU::Int tileAfter(const GPU::Float& coordinate);

    static GPU::Float xAt(const GPU::Float4& segment,
                          const GPU::Float& y,
                          const GPU::Float& slope);

    void addCrossing(const GPU::UInt& cellBase,
                     const GPU::UInt& height,
                     const GPU::UInt& tilesWide,
                     const GPU::UInt& column,
                     const GPU::Float& fromY,
                     const GPU::Float& toY,
                     const GPU::Float& winding);

    void fileUnder(const GPU::UInt& tile, const GPU::Float4& segment);
};

struct ClearKernel final : GPU::ComputeProgram
{
    ClearKernel();

    void define() override;

    GPU::Uniform<GPU::AtomicBuffer> cells;
    GPU::Uniform<GPU::AtomicBuffer> tileCounts;
    GPU::Uniform<GPU::UInt> cellCount;
    GPU::Uniform<GPU::UInt> tileCount;

    EACP_SHADER(cells, tileCounts, cellCount, tileCount)
};
} // namespace eacp::GPUWidgets
