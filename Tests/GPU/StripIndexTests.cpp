#include "Common.h"

#include <cstdint>
#include <optional>

// A strip topology drawn through drawIndexed, at both index widths and both
// in one pass. Metal and Vulkan take the index format from the draw; WebGPU
// fixes it in a strip pipeline, so a pipeline built without it fails the
// draw's validation and loses the whole frame there. Rendered off-screen and
// read back. Self-skips without a GPU device.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace StripIndexTests
{
namespace
{
constexpr auto targetSize = 40;

enum class Halves
{
    Left,
    Right,
    Both
};

bool isGreen(const Graphics::Color& c)
{
    return c.g > 0.5f && c.r < 0.5f;
}

bool isRed(const Graphics::Color& c)
{
    return c.r > 0.5f && c.g < 0.5f;
}

struct StripView final : GPUView
{
    StripView()
        : library(Device::shared().makeShaderLibrary(
              nativeShaderSource("BaseVertex/green")
                  .withVertex("vertexMain")
                  .withFragment("fragmentMain")))
        , vertexBuffer(Device::shared().makeBuffer(halfQuads))
        , leftIndices(Device::shared().makeBuffer(leftQuad, BufferUsage::Index))
        , rightIndices(Device::shared().makeBuffer(rightQuad, BufferUsage::Index))
        , pipeline(makePipeline())
    {
    }

    RenderPipeline makePipeline()
    {
        setSampleCount(1);

        auto descriptor =
            RenderPipelineDescriptor {.library = &library,
                                      .topology = PrimitiveTopology::TriangleStrip,
                                      .sampleCount = sampleCount()};
        descriptor.vertexLayout.attribute(VertexFormat::Float2, 0);
        descriptor.vertexLayout.stride = sizeof(float) * 2;

        return Device::shared().makeRenderPipeline(descriptor);
    }

    void render(Frame& frame) override
    {
        auto pass = frame.beginPass({{1.f, 0.f, 0.f, 1.f}});

        pass.setPipeline(pipeline);
        pass.setVertexBuffer(vertexBuffer);

        if (halves != Halves::Right)
            pass.drawIndexed(leftIndices, 4, IndexFormat::UInt16);

        if (halves != Halves::Left)
            pass.drawIndexed(rightIndices, 4, IndexFormat::UInt32);
    }

    // clang-format off
    static constexpr float halfQuads[] = {
        -1.f, -1.f,  0.f, -1.f,  -1.f, 1.f,  0.f, 1.f, // 0..3: the left half
         0.f, -1.f,  1.f, -1.f,   0.f, 1.f,  1.f, 1.f, // 4..7: the right half
    };
    // clang-format on

    static constexpr std::uint16_t leftQuad[] = {0, 1, 2, 3};
    static constexpr std::uint32_t rightQuad[] = {4, 5, 6, 7};

    Halves halves = Halves::Both;

    ShaderLibrary library;
    Buffer vertexBuffer;
    Buffer leftIndices;
    Buffer rightIndices;
    RenderPipeline pipeline;
};

std::optional<Graphics::Image> renderHalves(Halves halves)
{
    if (!Device::shared().isValid())
        return std::nullopt;

    auto view = StripView {};
    check(view.pipeline.isValid());

    if (!view.pipeline.isValid())
        return std::nullopt;

    view.setBounds({0.f, 0.f, (float) targetSize, (float) targetSize});
    view.halves = halves;
    return view.renderToImage(1.f);
}

bool leftIsGreen(const Graphics::Image& image)
{
    return isGreen(image.at(2, 20)) && isGreen(image.at(19, 20));
}

bool rightIsGreen(const Graphics::Image& image)
{
    return isGreen(image.at(20, 20)) && isGreen(image.at(38, 20));
}

bool rightIsRed(const Graphics::Image& image)
{
    return isRed(image.at(20, 20)) && isRed(image.at(38, 20));
}

bool leftIsRed(const Graphics::Image& image)
{
    return isRed(image.at(2, 20)) && isRed(image.at(19, 20));
}
} // namespace

auto tSixteenBitStrip = test("StripIndex/sixteenBitIndicesDrawAStrip") = []
{
    auto image = renderHalves(Halves::Left);

    if (!image)
        return;

    check(image->isValid() && image->width() == targetSize);
    check(leftIsGreen(*image));
    check(rightIsRed(*image));
};

auto tThirtyTwoBitStrip = test("StripIndex/thirtyTwoBitIndicesDrawAStrip") = []
{
    auto image = renderHalves(Halves::Right);

    if (!image)
        return;

    check(image->isValid() && image->width() == targetSize);
    check(leftIsRed(*image));
    check(rightIsGreen(*image));
};

// One pipeline, both widths in one pass: the second draw must not inherit the
// first's index format.
auto tBothWidthsInOnePass = test("StripIndex/bothWidthsInOnePass") = []
{
    auto image = renderHalves(Halves::Both);

    if (!image)
        return;

    check(image->isValid() && image->width() == targetSize);
    check(leftIsGreen(*image));
    check(rightIsGreen(*image));
};
} // namespace StripIndexTests
