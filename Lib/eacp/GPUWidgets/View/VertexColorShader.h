#pragma once

#include "../Common.h"

#include "Vertices.h"

namespace eacp::GPUWidgets
{
// Fills a GradientVertex mesh with interpolated per-vertex colour.
struct VertexColorShader final : GPU::ShaderProgram
{
    VertexColorShader();

    void define() override;

    GPU::Uniform<GPU::Float2> viewport; // logical width/height paths map into

    EACP_SHADER(viewport)
};
} // namespace eacp::GPUWidgets
