#include "CanvasDisplay.h"

namespace eacp::CanvasGPU
{
namespace
{
constexpr DisplayCorner displayQuad[] = {
    {{-1.f, -1.f}},
    {{1.f, -1.f}},
    {{-1.f, 1.f}},
    {{1.f, -1.f}},
    {{1.f, 1.f}},
    {{-1.f, 1.f}},
};
} // namespace

DisplayShader::DisplayShader()
{
    compile();
}

void DisplayShader::define()
{
    setPosition(float4(vertexInput(&DisplayCorner::position), 0.f, 1.f));

    auto place = fragmentCoordinate();
    auto x = toUInt(place.x());
    auto y = toUInt(place.y());
    auto isInside = x < canvasWidth && y < canvasHeight;
    auto index = select(isInside, y * canvasWidth + x, 0u);

    setFragment(unpackUnorm8x4(select(isInside, pixels[index], 0u)));
}

void CanvasDisplay::prepareFor(GPU::PixelFormat format, int sampleCount)
{
    if (!shader)
        shader.emplace().setVertices(displayQuad);

    if (format == preparedFormat && sampleCount == preparedSampleCount)
        return;

    shader->prepare(sampleCount,
                    false,
                    GPU::PrimitiveTopology::Triangles,
                    GPU::BlendMode::None,
                    format);
    preparedFormat = format;
    preparedSampleCount = sampleCount;
}

void CanvasDisplay::draw(GPU::Frame& frame,
                         const GPU::Buffer& pixels,
                         int width,
                         int height,
                         int sampleCount)
{
    prepareFor(GPU::pixelFormatFor(frame.drawableFormat()), sampleCount);

    shader->pixels = pixels;
    shader->canvasWidth = (unsigned) width;
    shader->canvasHeight = (unsigned) height;

    auto pass = frame.beginPass({Graphics::Color::transparent()});
    pass.draw(*shader);
}
} // namespace eacp::CanvasGPU
