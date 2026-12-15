#include "CodegenCommon.h"

#include <eacp/Core/Utils/Format.h>

#include <string>

// Every texture slot a render stage has, declared at once, in all four
// dialects: each texture's binding by slot up to the sixteenth, and the HLSL
// storage buffers above every texture register. What the device makes of it
// is TextureSlotTests'.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace TextureSlotCodegenTests
{
namespace
{
// Sixteen textures, each sampled, and a storage buffer read beside them, all
// in the fragment stage.
struct EverySlotGraph
{
    EverySlotGraph()
    {
        auto position = builder.vertexInput<Float2>();
        auto uv = builder.vertexInput<Float2>();
        auto scales = builder.inputBuffer();

        builder.position(float4(position, 0.f, 1.f));

        auto coordinate = builder.varying(uv);
        auto colour = sample(builder.texture(), coordinate);

        for (auto slot = 1; slot < maxTextureSlots; ++slot)
            colour = colour + sample(builder.texture(), coordinate);

        builder.fragment(colour * scales[0u]);
    }

    ShaderBuilder builder;
};

std::string lastSlot()
{
    return Strings::toString(maxTextureSlots - 1);
}
} // namespace

auto tSixteenSlots = test("TextureSlotCodegen/aStageHasSixteenTextureSlots") = []
{
    check(maxTextureSlots == 16);
    check(maxTextureSlots == RenderPass::maxStageTextureSlots);
    check(maxComputeTextureSlots == 8);
    check(maxComputeTextureSlots <= maxTextureSlots);
};

auto tHlslRegisters =
    test("TextureSlotCodegen/hlslBuffersStartAboveTheSixteenthTexture") = []
{
    auto graph = EverySlotGraph {};
    auto hlsl = emitHlsl(graph.builder.graph());

    check(RenderPass::bufferRegisterBase >= maxTextureSlots);

    checkAll(hlsl,
             {"Texture2D texture0 : register(t0);",
              "Texture2D texture8 : register(t8);",
              "Texture2D texture15 : register(t15);",
              "SamplerState samplerConfig0 : register(s0);",
              "StructuredBuffer<float> buffer0 : register(t16);"});

    check(
        contains(hlsl,
                 Strings::format("StructuredBuffer<float> buffer0 : register(t{});",
                                 RenderPass::bufferRegisterBase)));
};

auto tMetalIndices = test("TextureSlotCodegen/metalDeclaresTextureFifteen") = []
{
    auto graph = EverySlotGraph {};
    auto metal = emitMetal(graph.builder.graph());

    checkAll(metal,
             {"texture2d<float> texture8 [[texture(8)]]",
              "texture2d<float> texture15 [[texture(15)]]"});
};

auto tGlslBindings = test("TextureSlotCodegen/glslBindsTextureFifteenAt23") = []
{
    auto graph = EverySlotGraph {};
    auto glsl = emitGlsl(graph.builder.graph());

    check(vulkanTextureBinding(maxTextureSlots - 1) == 23);
    check(vulkanTextureBinding(maxTextureSlots - 1) < vulkanBufferBinding(0));

    check(contains(glsl,
                   Strings::format("layout(set = 0, binding = {}) uniform "
                                   "sampler2D texture{};",
                                   vulkanTextureBinding(maxTextureSlots - 1),
                                   lastSlot())),
          glsl);

    expectGlslCompiles(graph.builder.graph());
};

auto tWgslBindings = test("TextureSlotCodegen/wgslBindsTextureFifteen") = []
{
    auto graph = EverySlotGraph {};
    auto wgsl = emitWgsl(graph.builder.graph());

    check(contains(wgsl,
                   Strings::format("@group(0) @binding({}) var texture{}: "
                                   "texture_2d<f32>;",
                                   webgpuTextureBinding(maxTextureSlots - 1),
                                   lastSlot())),
          wgsl);
    check(contains(wgsl,
                   Strings::format("@group(0) @binding({}) var sampler{}: sampler;",
                                   webgpuSamplerBinding(maxTextureSlots - 1),
                                   lastSlot())),
          wgsl);
};
} // namespace TextureSlotCodegenTests
