#pragma once

#include "PrefixSum.h"

namespace eacp::GPU
{
class Texture;
}

namespace eacp::GPUWidgets
{
class PathRasterizer;

// Rasterizes many paths into one target texture in one run of dispatches. See
// the module README for usage.
class CoverageBatch
{
public:
    CoverageBatch() = default;

    void begin(const GPU::Texture& targetToUse);

    // Copies what it needs; the rasterizer must have had setPath and a target
    // in the batch's texture set.
    void add(const PathRasterizer& rasterizer);

    constexpr bool isEmpty() const { return paths == 0; }
    constexpr int getPathCount() const { return paths; }

    // End the compute pass before the render pass that samples the coverage.
    void dispatch(GPU::ComputePass& pass);

    constexpr int getDispatchCount() const { return dispatches; }
    constexpr int getBufferUpdateCount() const { return bufferUpdates; }

    // Held for the largest batch so far.
    std::int64_t getReservedBytes() const;

private:
    void upload();
    void buildTiles(GPU::ComputePass& pass);

    std::optional<GPU::Buffer> segmentBuffer;
    std::optional<GPU::Buffer> segmentStartBuffer;
    std::optional<GPU::Buffer> scanStartBuffer;
    std::optional<GPU::Buffer> recordBuffer;
    std::optional<GPU::Buffer> blockBuffer;

    std::optional<GPU::Buffer> cellBuffer;
    std::optional<GPU::Buffer> tileCountBuffer;
    std::optional<GPU::Buffer> tileOffsetBuffer;
    std::optional<GPU::Buffer> entryBuffer;

    PrefixSum tileSum;

    Vector<float> segments;
    Vector<float> records;
    Vector<float> blockOffsets;

    Vector<float> segmentStarts;
    Vector<float> scanStarts;

    const GPU::Texture* target = nullptr;
    int paths = 0;
    int blocks = 0;
    int cells = 0;
    int tiles = 0;
    int entries = 0;
    int scanRows = 0;
    int gridColumns = 0;
    int dispatches = 0;
    int bufferUpdates = 0;

    bool uploaded = false;
};
} // namespace eacp::GPUWidgets
