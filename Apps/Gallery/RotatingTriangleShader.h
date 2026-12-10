#pragma once

#include <eacp/GPU/GPU.h>

// Header-only, for the apps linking eacp-gpu: eacp-gallery itself does not.

namespace eacp::Gallery
{
struct RotatingTriangleVertex
{
    Maths::Vec2 position;
    Graphics::Color color;
};
} // namespace eacp::Gallery

EACP_SHADER_VALUE(eacp::Graphics::Color, Float4)

namespace eacp::Gallery
{
// A triangle in clip space turned by `angle` about the origin, its height
// scaled by `aspect` (width over height) so it keeps its shape in any window.
struct RotatingTriangleShader final : GPU::ShaderProgram
{
    RotatingTriangleShader() { compile(); }

    void define() override
    {
        auto position = vertexInput(&RotatingTriangleVertex::position);
        auto color = vertexInput(&RotatingTriangleVertex::color);

        auto c = cos(angle);
        auto s = sin(angle);
        auto px = position.x();
        auto py = position.y();
        auto rotated = float2(px * c - py * s, (px * s + py * c) * aspect);

        setPosition(float4(rotated, 0.0f, 1.0f));
        setFragment(varying(color));
    }

    GPU::Uniform<GPU::Float> angle;
    GPU::Uniform<GPU::Float> aspect;

    EACP_SHADER(angle, aspect)
};
} // namespace eacp::Gallery
