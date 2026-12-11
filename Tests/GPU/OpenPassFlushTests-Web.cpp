#include "Common.h"

// Frame::flush with a pass open is refused, as beginCompute and
// copyNativeDrawable are: submitting would end the recording the pass still
// writes into, which the pass's end then touches after it is gone. The pass
// goes on as if flush had not been called, so its draw is in the picture.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace OpenPassFlushTestsWeb
{
namespace
{
constexpr auto targetSize = 16;

bool isGreen(const Graphics::Color& c)
{
    return c.g > 0.5f && c.r < 0.5f;
}

struct FlushMidPassView final : GPUView
{
    FlushMidPassView()
        : library(Device::shared().makeShaderLibrary(
              nativeShaderSource("BaseVertex/green")
                  .withVertex("vertexMain")
                  .withFragment("fragmentMain")))
        , vertexBuffer(Device::shared().makeBuffer(coveringTriangle))
        , pipeline(makePipeline())
    {
    }

    RenderPipeline makePipeline()
    {
        setSampleCount(1);

        auto descriptor = RenderPipelineDescriptor {.library = &library,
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
        frame.flush();
        pass.draw(3);
        pass.end();

        frame.flush();
    }

    static constexpr float coveringTriangle[] = {-1.f, -1.f, 3.f, -1.f, -1.f, 3.f};

    ShaderLibrary library;
    Buffer vertexBuffer;
    RenderPipeline pipeline;
};

int countGreen(const Graphics::Image& image)
{
    auto total = 0;

    for (auto y = 0; y < image.height(); ++y)
        for (auto x = 0; x < image.width(); ++x)
            if (isGreen(image.at(x, y)))
                ++total;

    return total;
}
} // namespace

auto tFlushWithAPassOpenIsRefused =
    test("OpenPassFlush/flushWithAPassOpenIsRefused") = []
{
    if (!Device::shared().isValid() || !Device::shared().supportsReadback())
        return;

    auto view = FlushMidPassView {};
    check(view.pipeline.isValid());

    if (!view.pipeline.isValid())
        return;

    view.setBounds({0.f, 0.f, (float) targetSize, (float) targetSize});

    auto image = view.renderToImage(1.f);

    check(image.isValid() && image.width() == targetSize);
    check(countGreen(image) == targetSize * targetSize);
};
} // namespace OpenPassFlushTestsWeb
