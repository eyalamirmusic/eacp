#pragma once

#include "../Common.h"

#include "Vertices.h"

namespace eacp::GPUWidgets
{
// Fills a FillVertex mesh in a flat colour; positions are top-left origin, y down.
struct PathFillShader final : GPU::ShaderProgram
{
    PathFillShader();

    void define() override;

    GPU::Uniform<GPU::Float2> viewport; // logical width/height paths map into
    GPU::Uniform<GPU::Float4> color;

    EACP_SHADER(viewport, color)
};
} // namespace eacp::GPUWidgets
