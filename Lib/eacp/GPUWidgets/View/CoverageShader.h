#pragma once

#include "../Common.h"

#include "Vertices.h"

namespace eacp::GPUWidgets
{
// Paints a solid colour through a PathRasterizer coverage mask, blended.
struct CoverageShader final : GPU::ShaderProgram
{
    CoverageShader();

    void define() override;

    // Call in place of prepare().
    void prepareQuad(int sampleCount);

    // pixelRect is in device pixels, top-left origin: getCoveredBounds() times
    // the rasterizer's scale. Call setViewport first.
    void drawMask(GPU::RenderPass& pass,
                  const GPU::Texture& maskToDraw,
                  const Graphics::Rect& pixelRect,
                  const Graphics::Color& fill);

    void setViewport(float pixelWidth, float pixelHeight);

    GPU::Uniform<GPU::Float2> viewport; // device pixels
    GPU::Uniform<GPU::Float4> rect; // x, y, w, h in device pixels
    GPU::Uniform<GPU::Float4> color;
    GPU::Uniform<GPU::Texture2D> mask;

    EACP_SHADER(viewport, rect, color, mask)
};
} // namespace eacp::GPUWidgets
