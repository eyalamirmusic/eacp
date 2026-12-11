#pragma once

#include "../TestShaders.h"
#include "CodegenCommon.h"

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/GPU/Codegen/PackedScalars.h>
#include <eacp/GPU/GPU.h>

#include <ShaderWarningsAsErrors.h>

#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

inline bool hasDevice()
{
    return eacp::GPU::Device::shared().isValid();
}

struct QuadVertex
{
    float position[2];
};

// The same with a texture coordinate, v running down from the top.
struct TexturedQuadVertex
{
    float position[2];
    float uv[2];
};

EACP_SHADER_VALUE(QuadVertex, Float2)
EACP_SHADER_VALUE(TexturedQuadVertex, Float2)

// The whole target as two triangles, counter-clockwise in clip space - the
// space setPosition writes, with y up - so front faces under eacp's convention.
constexpr QuadVertex fullQuad[] = {
    {{-1.f, -1.f}},
    {{1.f, -1.f}},
    {{-1.f, 1.f}},
    {{1.f, -1.f}},
    {{1.f, 1.f}},
    {{-1.f, 1.f}},
};

constexpr TexturedQuadVertex fullTexturedQuad[] = {
    {{-1.f, -1.f}, {0.f, 1.f}},
    {{1.f, -1.f}, {1.f, 1.f}},
    {{-1.f, 1.f}, {0.f, 0.f}},
    {{1.f, -1.f}, {1.f, 1.f}},
    {{1.f, 1.f}, {1.f, 0.f}},
    {{-1.f, 1.f}, {0.f, 0.f}},
};

// WARP's ARM64 JIT access-violates running the three largest kernels in the
// suite - TypesDevice's 4x4 matrix kernel, Float16Device's builtins and its
// four-column matrices - from FXC's DXBC and DXC's DXIL alike, at a PC in no
// loaded module, while every smaller kernel runs and the same DXBC runs on
// x64 WARP and on a hardware adapter. Those cases keep their CPU halves on
// that machine and leave the GPU one out (CrossCheck::cpuOnlyWhen).
// EACP_TEST_WARP_ARM64=1 runs them anyway, to see whether a newer WARP
// still crashes.
inline bool isWarpOnArm64()
{
    if (eacp::getEnvFlag("EACP_TEST_WARP_ARM64"))
        return false;

    return eacp::Platform::architectureName() == "arm64"
           && contains(eacp::GPU::Device::shared().name(), "Basic Render Driver");
}

// The hand-written twins, one per dialect. The GLSL one also goes through
// eacp-spirv wherever that is built, so one that has drifted fails there. The
// WGSL one follows the MSL one, whose conventions WebGPU shares.
struct ShaderTwins
{
    std::string msl;
    std::string hlsl;
    std::string glsl;
    std::string wgsl;
};

// The twins of one shader under Shaders/: "Scissor/green" is
// Scissor/green.metal, .hlsl, .glsl and .wgsl. A dialect without a file is
// empty, as a missing twin always was.
inline ShaderTwins shaderTwins(
    std::string_view name,
    const std::source_location& location = std::source_location::current())
{
    const auto base = std::string {name};
    auto twins = ShaderTwins {testShaderFile(base + ".metal"),
                              testShaderFile(base + ".hlsl"),
                              testShaderFile(base + ".glsl"),
                              testShaderFile(base + ".wgsl")};

    nano::check(!twins.msl.empty() || !twins.hlsl.empty() || !twins.glsl.empty()
                    || !twins.wgsl.empty(),
                "no shader files named " + base,
                location);
    return twins;
}

inline eacp::GPU::ShaderSource nativeDialect(ShaderTwins twins)
{
    return eacp::GPU::ShaderSource::native({std::move(twins.msl),
                                            std::move(twins.hlsl),
                                            std::move(twins.glsl),
                                            std::move(twins.wgsl)});
}

inline eacp::GPU::ShaderSource nativeDialect(
    std::string_view name,
    const std::source_location& location = std::source_location::current())
{
    return nativeDialect(shaderTwins(name, location));
}

inline eacp::GPU::ShaderSource nativeDialect(std::string msl,
                                             std::string hlsl,
                                             std::string glsl,
                                             std::string wgsl)
{
    return nativeDialect(ShaderTwins {
        std::move(msl), std::move(hlsl), std::move(glsl), std::move(wgsl)});
}

inline eacp::GPU::ShaderSource nativeShaderSource(
    ShaderTwins twins,
    const std::source_location& location = std::source_location::current())
{
    expectGlslCompiles(twins.glsl, false, location);
    return nativeDialect(std::move(twins));
}

inline eacp::GPU::ShaderSource nativeShaderSource(
    std::string_view name,
    const std::source_location& location = std::source_location::current())
{
    return nativeShaderSource(shaderTwins(name, location), location);
}

inline eacp::GPU::ShaderSource nativeShaderSource(
    std::string msl,
    std::string hlsl,
    std::string glsl,
    std::string wgsl,
    const std::source_location& location = std::source_location::current())
{
    return nativeShaderSource(
        ShaderTwins {
            std::move(msl), std::move(hlsl), std::move(glsl), std::move(wgsl)},
        location);
}

inline eacp::GPU::ShaderSource nativeComputeShaderSource(
    ShaderTwins twins,
    const std::source_location& location = std::source_location::current())
{
    expectGlslCompiles(twins.glsl, true, location);
    return nativeDialect(std::move(twins));
}

inline eacp::GPU::ShaderSource nativeComputeShaderSource(
    std::string_view name,
    const std::source_location& location = std::source_location::current())
{
    return nativeComputeShaderSource(shaderTwins(name, location), location);
}

inline eacp::GPU::ShaderSource nativeComputeShaderSource(
    std::string msl,
    std::string hlsl,
    std::string glsl,
    std::string wgsl,
    const std::source_location& location = std::source_location::current())
{
    return nativeComputeShaderSource(
        ShaderTwins {
            std::move(msl), std::move(hlsl), std::move(glsl), std::move(wgsl)},
        location);
}

// A vertex-only source: no fragment entry, so only the vertex stage is checked.
inline eacp::GPU::ShaderSource nativeVertexOnlySource(
    ShaderTwins twins,
    const std::source_location& location = std::source_location::current())
{
#ifdef EACP_HAS_SPIRV
    expectStageCompiles(eacp::GPU::Spirv::Stage::Vertex, twins.glsl, location);
#else
    (void) location;
#endif
    auto source = nativeDialect(std::move(twins));
    source.withVertex("vertexMain").withFragment({});
    return source;
}

inline eacp::GPU::ShaderSource nativeVertexOnlySource(
    std::string_view name,
    const std::source_location& location = std::source_location::current())
{
    return nativeVertexOnlySource(shaderTwins(name, location), location);
}

using FrameDraw = std::function<void(eacp::GPU::Frame&)>;

// A view whose one frame, rendered off-screen, runs `draw`. Unless the frame
// is bare, the drawable gets a black pass of its own after it, since a frame
// with nothing to present has nothing for the snapshot to hand back.
struct FrameRunner final : eacp::GPU::GPUView
{
    explicit FrameRunner(int samples = 1, bool bare = false)
        : bare(bare)
    {
        setSampleCount(samples);
    }

    void render(eacp::GPU::Frame& frame) override
    {
        draw(frame);

        if (!bare)
            frame.beginPass({eacp::Graphics::Color::black()});
    }

    FrameDraw draw = [](eacp::GPU::Frame&) {};
    bool bare;
};

inline eacp::Graphics::Image
    runFrame(FrameDraw draw, float size = 4.f, int samples = 1, bool bare = false)
{
    auto view = FrameRunner {samples, bare};
    view.draw = std::move(draw);
    view.setBounds({0.f, 0.f, size, size});
    return view.renderToImage(1.f);
}

// A frame without the closing pass: `draw` fills the drawable itself, or
// leaves it alone.
inline eacp::Graphics::Image
    runBareFrame(FrameDraw draw, float size = 4.f, int samples = 1)
{
    return runFrame(std::move(draw), size, samples, true);
}

// One 1-thread dispatch of `kernel` inside a frame, after `before`, read back
// as `records` float4s from its storage `output`.
template <typename Kernel>
eacp::Vector<float> runKernelInFrame(
    Kernel& kernel,
    int records,
    const FrameDraw& before = [](eacp::GPU::Frame&) {},
    const std::source_location& location = std::source_location::current())
{
    using namespace eacp::GPU;

    auto& device = Device::shared();
    const auto bytes = (std::int64_t) records * 16;
    auto output = device.makeBuffer(bytes, BufferUsage::Storage);
    kernel.output = output;
    kernel.prepare(device);
    nano::check(kernel.pipeline().isValid(), location);

    auto values = eacp::Vector<float>((std::size_t) records * 4);

    auto draw = [&](Frame& frame)
    {
        before(frame);

        {
            auto pass = frame.beginCompute();
            pass.dispatch(kernel, 1);
        }

        frame.flush();
        output.read(values.data(), bytes);
    };

    nano::check(runFrame(draw).isValid(), location);
    return values;
}

// The pixel at (x, y) of `view` snapshotted at width x height, or a clear
// colour if the snapshot failed, which is a failed check too.
inline eacp::Graphics::Color snapshotPixel(
    eacp::GPU::GPUView& view,
    int width,
    int height,
    int x,
    int y,
    const std::source_location& location = std::source_location::current())
{
    view.setBounds({0.f, 0.f, (float) width, (float) height});

    const auto image = view.renderToImage(1.f);
    nano::check(image.isValid(), location);

    if (!image.isValid())
        return {};

    return image.at(x, y);
}

// One image of an RGBA8 texture at `level`: `slice` is the array layer, the
// cube face or, in a volume, the z.
inline eacp::Vector<std::uint32_t>
    readLevel(const eacp::GPU::Texture& texture, int level, int slice = 0)
{
    using namespace eacp::GPU;

    const auto volume = texture.kind() == TextureType::ThreeD;
    auto region = TextureRegion::wholeLevel(level, volume ? 0 : slice);

    if (volume)
    {
        region.origin.z = slice;
        region.size.depth = 1;
    }

    auto values = eacp::Vector<std::uint32_t> {};
    values.resize((std::size_t) (mipExtent(texture.width(), level)
                                 * mipExtent(texture.height(), level)));
    texture.readSubresource(region, values.data());
    return values;
}

// One channel of a texel of an unorm, half or float format, as a float.
inline float
    channelOf(eacp::GPU::TextureFormat format, const std::uint8_t* texel, int channel)
{
    using eacp::GPU::TextureFormat;

    auto bits = std::uint16_t {};
    auto value = 0.f;

    switch (format)
    {
        case TextureFormat::R8Unorm:
        case TextureFormat::RG8Unorm:
        case TextureFormat::RGBA8Unorm:
            return (float) texel[channel] / 255.f;

        case TextureFormat::R16Float:
        case TextureFormat::RG16Float:
        case TextureFormat::RGBA16Float:
            std::memcpy(&bits, texel + channel * 2, sizeof(bits));
            return eacp::GPU::halfToFloat(bits);

        case TextureFormat::R16Unorm:
            std::memcpy(&bits, texel + channel * 2, sizeof(bits));
            return (float) bits / 65535.f;

        default:
            std::memcpy(&value, texel + channel * 4, sizeof(value));
            return value;
    }
}

using PassDraw = std::function<void(eacp::GPU::RenderPass&)>;

// One pass into `target`, cleared to `clear`, read back into `pixels` before
// the frame ends.
inline void drawAndReadTarget(
    const eacp::GPU::Texture& target,
    void* pixels,
    const PassDraw& draw,
    const eacp::Graphics::Color& clear = eacp::Graphics::Color::black(),
    const std::source_location& location = std::source_location::current())
{
    auto drawFrame = [&](eacp::GPU::Frame& frame)
    {
        {
            auto descriptor = eacp::GPU::RenderPassDescriptor {};
            descriptor.clearColor = clear;

            auto pass = frame.beginPass(target, descriptor);
            draw(pass);
        }

        frame.flush();
        target.read(pixels);
    };

    nano::check(runFrame(drawFrame, (float) target.width()).isValid(), location);
}

// One pass into a fresh size-by-size R32Float target (with a depth plane when
// asked) cleared to -1, read back.
inline eacp::Vector<float> drawIntoFloatTarget(
    int size,
    const PassDraw& draw,
    bool depth = false,
    const std::source_location& location = std::source_location::current())
{
    auto descriptor =
        eacp::GPU::TextureDescriptor {.width = size,
                                      .height = size,
                                      .format = eacp::GPU::TextureFormat::R32Float,
                                      .renderTarget = true,
                                      .depth = depth};

    auto target = eacp::GPU::Device::shared().makeTexture(descriptor);
    auto pixels = eacp::Vector<float> {};
    pixels.resize((std::size_t) (size * size));

    drawAndReadTarget(target, pixels.data(), draw, {-1.f, 0.f, 0.f, 1.f}, location);
    return pixels;
}
