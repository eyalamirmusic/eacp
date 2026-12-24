#pragma once

#include "../Common.h"

#include <eacp/GPU/Buffer/StreamingBuffers.h>
#include <eacp/GPUWidgets/Path/CoverageBatch.h>

namespace eacp::GPU
{
class Frame;
}

namespace eacp::Canvas
{
class ParallelRasterizer;
}

namespace eacp::UI
{
class CanvasMask;

// Rasterizes many CanvasMasks on the CPU's cores and copies each into its own
// rect of one texture.
class CanvasMaskBatch
{
public:
    CanvasMaskBatch();

    void begin();

    // The mask must stay alive and unchanged until upload().
    void add(const CanvasMask& mask, int x, int y);

    // No pass may be open. The copies run in order with the frame's passes.
    void upload(GPU::Frame& frame, const GPU::Texture& target);

private:
    struct Placed
    {
        const CanvasMask* mask = nullptr;
        int x = 0;
        int y = 0;
    };

    Vector<Placed> masks;
    Pimpl<Canvas::ParallelRasterizer> rasterizer;
    Vector<std::uint8_t> texels;
    GPU::StreamingBuffers staging {GPU::BufferUsage::Vertex};
};

// The masks one walk of the tree made, by the renderer each one goes through.
struct MaskBatches
{
    void begin(const GPU::Texture& targetToUse);

    // No pass may be open.
    void rasterize(GPU::Frame& frame);

    GPUWidgets::CoverageBatch compute;
    CanvasMaskBatch canvas;

private:
    const GPU::Texture* target = nullptr;
};
} // namespace eacp::UI
