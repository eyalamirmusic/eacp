#pragma once

#include "ClipMask.h"
#include "CoverageAtlas.h"
#include "Layer.h"

#include <eacp/GPU/Codegen/Forward.h>

namespace eacp::UI
{
// Draws a layer's texture immediately, one draw per layer: flush the batching
// renderers before `draw`.
class LayerRenderer
{
public:
    LayerRenderer(Point logicalSizeToUse,
                  int sampleCountToUse,
                  GPU::PixelFormat colorFormatToUse = GPU::PixelFormat::BGRA8Unorm);

    ~LayerRenderer();

    void setLogicalSize(Point size);

    // Device pixels per point of the target.
    void setPixelScale(float scale);

    // `destination` is where the layer's bounds land before its transform.
    void draw(GPU::RenderPass& pass,
              const Layer& layer,
              const Rect& destination,
              const ClipMask& clip,
              const CoverageAtlas& atlas);

    static void forEachShaderGraph(const GPU::ShaderGraphVisitor& visit);

private:
    struct Program;

    Point logicalSize;
    float pixelScale = 1.f;
    int sampleCount = 1;
    GPU::PixelFormat colorFormat = GPU::PixelFormat::BGRA8Unorm;

    OwningPointer<Program> program;
};
} // namespace eacp::UI
