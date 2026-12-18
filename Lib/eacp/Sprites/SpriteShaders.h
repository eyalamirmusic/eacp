#pragma once

#include <eacp/GPU/Codegen/Codegen.h>

namespace eacp::Sprites
{
struct SpriteShader final : GPU::ShaderProgram
{
    explicit SpriteShader(GPU::TextureSampling sampling);

    void define() override;

    GPU::Uniform<GPU::Float2> screenSize;
    GPU::Uniform<GPU::Texture2D> image;

    EACP_SHADER(screenSize, image)
};

// Not instanced, deliberately: a video frame is one quad per draw.
struct Nv12Shader final : GPU::ShaderProgram
{
    explicit Nv12Shader(GPU::TextureSampling sampling);

    void define() override;

    GPU::Uniform<GPU::Float2> screenSize;
    GPU::Uniform<GPU::Float2> origin;
    GPU::Uniform<GPU::Float2> edgeX;
    GPU::Uniform<GPU::Float2> edgeY;
    GPU::Uniform<GPU::Float4> tint;

    // (lumaOffset, lumaScale, chromaOffset, chromaScale)
    GPU::Uniform<GPU::Float4> yuvRange;
    // (redV, greenU, greenV, blueU)
    GPU::Uniform<GPU::Float4> yuvMatrix;

    GPU::Uniform<GPU::Texture2D> luma;
    GPU::Uniform<GPU::Texture2D> chroma;

    EACP_SHADER(
        screenSize, origin, edgeX, edgeY, tint, yuvRange, yuvMatrix, luma, chroma)
};
} // namespace eacp::Sprites
