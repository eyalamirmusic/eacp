#include "Common.h"

#include <cmath>
#include <functional>

// Every uncompressed float and normalised format as a render target, drawn
// into by a pipeline built for pixelFormatFor(that format): the one- and
// two-channel formats a G-buffer, an occlusion buffer or a motion buffer is
// kept in, at their own size rather than widened. The shaders are
// hand-written.
//
// Self-skips without a device, and on the web skips formats the adapter can't
// render into.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace FormatTargetTests
{
namespace
{
constexpr auto targetSize = 4;

struct TargetFormat
{
    TextureFormat format;
    int channels;
};

constexpr TargetFormat targetFormats[] = {
    {TextureFormat::R8Unorm, 1},
    {TextureFormat::RG8Unorm, 2},
    {TextureFormat::R16Float, 1},
    {TextureFormat::RG16Float, 2},
    {TextureFormat::RG32Float, 2},
    {TextureFormat::R16Unorm, 1},
};
} // namespace

auto tFormatTargetDraws = test("FormatTarget/aPassDrawsIntoEachFormat") = []
{
    if (!Device::shared().isValid())
        return;

    // (0.25, 0.5, 0.75, 1): exact in a half and within a step of eight bits.
    auto source = nativeShaderSource("FormatTarget/flat");
    auto library = Device::shared().makeShaderLibrary(
        source.withVertex("vertexMain").withFragment("fragmentMain"));
    auto quad = Device::shared().makeBuffer(fullQuad, sizeof(fullQuad));

    for (const auto& target: targetFormats)
    {
        if (Platform::isWeb()
            && !Device::shared().supportsRenderTarget(target.format))
            continue;

        auto descriptor = TextureDescriptor {.width = targetSize,
                                             .height = targetSize,
                                             .format = target.format,
                                             .renderTarget = true};

        auto texture = Device::shared().makeTexture(descriptor);

        auto pipelineDescriptor = RenderPipelineDescriptor {
            .library = &library, .colorFormat = pixelFormatFor(target.format)};
        pipelineDescriptor.vertexLayout.attribute(VertexFormat::Float2, 0);
        pipelineDescriptor.vertexLayout.stride = sizeof(QuadVertex);

        auto pipeline = Device::shared().makeRenderPipeline(pipelineDescriptor);

        check(texture.isValid() && pipeline.isValid());

        runFrame(
            [&](Frame& frame)
            {
                auto pass = frame.beginPass(texture, {Graphics::Color::black()});
                pass.setPipeline(pipeline);
                pass.setVertexBuffer(quad);
                pass.draw(6);
            });

        const auto stride = bytesPerPixel(target.format);
        auto bytes = Vector<std::uint8_t> {};
        bytes.resize((std::size_t) (targetSize * targetSize * stride));
        texture.read(bytes.data());

        const float expected[] = {0.25f, 0.5f};

        for (auto texel = 0; texel < targetSize * targetSize; ++texel)
            for (auto channel = 0; channel < target.channels; ++channel)
                check(Maths::nearlyEqual(
                    channelOf(target.format, bytes.data() + texel * stride, channel),
                    expected[channel],
                    2.5e-3f));
    }
};
} // namespace FormatTargetTests
