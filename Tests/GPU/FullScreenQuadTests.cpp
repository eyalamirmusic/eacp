#include "Common.h"

// GPU::fullScreenQuad covers every pixel of the target, with clip space's y up
// arriving at the top of the image, and is front-facing, so a pipeline culling
// back faces still draws it.
//
// Self-skips without a GPU device.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace FullScreenQuadTests
{
namespace
{
constexpr auto quadViewWidth = 12;
constexpr auto quadViewHeight = 8;

struct PositionShader final : ShaderProgram
{
    PositionShader() { compile(); }

    void define() override
    {
        auto position = vertexInput(&FullScreenVertex::position);

        setPosition(float4(position, 0.f, 1.f));

        auto unit = varying(position * 0.5f + 0.5f);
        setFragment(float4(unit.x(), unit.y(), 1.f, 1.f));
    }

    EACP_SHADER()
};

struct QuadView final : GPUView
{
    explicit QuadView(CullMode cullMode)
    {
        setSampleCount(1);
        setBounds({0.f, 0.f, (float) quadViewWidth, (float) quadViewHeight});

        auto descriptor = RenderPipelineDescriptor {};
        descriptor.sampleCount = sampleCount();
        descriptor.cullMode = cullMode;

        shader.setVertices(fullScreenQuad);
        shader.prepare(descriptor);
    }

    void render(Frame& frame) override
    {
        auto pass = frame.beginPass({{0.f, 0.f, 0.f, 1.f}});
        pass.draw(shader);
    }

    PositionShader shader;
};

bool everyPixelIsDrawn(const Graphics::Image& image)
{
    for (auto y = 0; y < image.height(); ++y)
        for (auto x = 0; x < image.width(); ++x)
            if (image.at(x, y).b < 0.5f)
                return false;

    return true;
}
} // namespace

auto tFullScreenQuadCoversTheTarget =
    test("FullScreenQuad/coversEveryPixelUpright") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = QuadView {CullMode::None};
    auto image = view.renderToImage(1.f);

    check(image.isValid());
    check(everyPixelIsDrawn(image));

    const auto right = image.width() - 1;
    const auto bottom = image.height() - 1;

    check(image.at(0, 0).r < image.at(right, 0).r);
    check(image.at(0, 0).g > image.at(0, bottom).g);
};

auto tFullScreenQuadIsFrontFacing =
    test("FullScreenQuad/survivesBackFaceCulling") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = QuadView {CullMode::Back};
    auto image = view.renderToImage(1.f);

    check(image.isValid());
    check(everyPixelIsDrawn(image));
};
} // namespace FullScreenQuadTests
