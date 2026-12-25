#pragma once

#include <eacp/GPU/GPU.h>

#include <optional>

namespace eacp::CanvasGPU
{
struct DisplayCorner
{
    float position[2];
};

// A canvas's packed pixels, rows from the top, one to each pixel of the target and
// transparent outside the canvas.
struct DisplayShader final : GPU::ShaderProgram
{
    DisplayShader();

    void define() override;

    GPU::Uniform<GPU::UIntInputBuffer> pixels;
    GPU::Uniform<GPU::UInt> canvasWidth;
    GPU::Uniform<GPU::UInt> canvasHeight;

    EACP_SHADER(pixels, canvasWidth, canvasHeight)
};

class CanvasDisplay
{
public:
    void draw(GPU::Frame& frame,
              const GPU::Buffer& pixels,
              int width,
              int height,
              int sampleCount);

private:
    void prepareFor(GPU::PixelFormat format, int sampleCount);

    std::optional<DisplayShader> shader;
    GPU::PixelFormat preparedFormat = GPU::PixelFormat::BGRA8Unorm;
    int preparedSampleCount = 0;
};
} // namespace eacp::CanvasGPU

EACP_SHADER_VALUE(eacp::CanvasGPU::DisplayCorner, Float2)
