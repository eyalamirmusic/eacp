#pragma once

#include "../TestShaders.h"
#include "CodegenCommon.h"

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/GPU/GPU.h>

#include <ShaderWarningsAsErrors.h>

#include <functional>
#include <string>
#include <string_view>
#include <utility>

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
