#include "CodegenCommon.h"

#include <eacp/GPU/Codegen/ShaderProgram.h>

// Several fragment outputs: ShaderBuilder::fragment(target, value) and
// ShaderProgram::setFragment(target, value) write colour target n of a
// multi-target pass, declared [[color(n)]] in MSL, SV_Target<n> in HLSL,
// layout(location = n) out in GLSL and @location(n) in WGSL, each in its own
// type. One Float4 to target 0 is still returned bare. What a pass reads back
// from such a shader is FragmentOutputTests' business.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace FragmentOutputCodegenTests
{
namespace
{
struct GBufferShader
{
    explicit GBufferShader(bool withDepth = false)
    {
        auto position = builder.vertexInput<Float2>();
        builder.position(float4(position, 0.f, 1.f));
        auto carried = builder.varying(position);

        builder.fragment(float4(carried, 0.f, 1.f));
        builder.fragment(1, carried.x() * 2.f);
        builder.fragment(2, builder.unsignedInteger(7u));
        builder.fragment(3,
                         int4(builder.integer(-1),
                              builder.integer(2),
                              builder.integer(-3),
                              builder.integer(4)));

        if (withDepth)
            builder.fragmentDepth(builder.constant(0.25f));
    }

    ShaderBuilder builder;
};

struct GapShader
{
    GapShader()
    {
        auto position = builder.vertexInput<Float2>();
        builder.position(float4(position, 0.f, 1.f));

        builder.fragment(float4(position, 0.f, 1.f));
        builder.fragment(2, float2(builder.constant(0.5f), builder.constant(1.f)));
    }

    ShaderBuilder builder;
};

struct IdOnlyShader
{
    IdOnlyShader()
    {
        auto position = builder.vertexInput<Float2>();
        builder.position(float4(position, 0.f, 1.f));
        builder.fragment(0, builder.unsignedInteger(42u));
    }

    ShaderBuilder builder;
};

struct EarlyReturnShader
{
    EarlyReturnShader()
    {
        auto position = builder.vertexInput<Float2>();
        builder.position(float4(position, 0.f, 1.f));
        auto carried = builder.varying(position);

        auto id = builder.var(1u);
        auto leave = [&]
        {
            id = builder.unsignedInteger(9u);
            builder.returnEarly();
        };

        builder.ifThen(carried.x() > 0.f, leave);
        builder.fragment(float4(carried, 0.f, 1.f));
        builder.fragment(1, id);
    }

    ShaderBuilder builder;
};

struct TwoTargetVertex
{
    float position[2];
    float color[4];
};

struct TwoTargetProgram final : ShaderProgram
{
    Uniform<UInt> objectId;
    EACP_SHADER(objectId)

    TwoTargetProgram() { compile(); }

    void define() override
    {
        auto position = vertexInput(&TwoTargetVertex::position);
        auto color = varying(vertexInput(&TwoTargetVertex::color));

        setPosition(float4(position, 0.0f, 1.0f));
        setFragment(color);
        setFragment(1, objectId);
    }
};
} // namespace

auto tMetal = test("FragmentOutputCodegen/metalDeclaresAColorPerTarget") = []
{
    auto metal = emitMetal(GBufferShader {}.builder.graph());

    checkAll(metal,
             {"struct FragmentOut\n{\n"
              "    float4 color [[color(0)]];\n"
              "    float color1 [[color(1)]];\n"
              "    uint color2 [[color(2)]];\n"
              "    int4 color3 [[color(3)]];\n"
              "};",
              "fragment FragmentOut fragmentMain(",
              "output.color = ",
              "output.color1 = ",
              "output.color2 = ",
              "output.color3 = ",
              "return output;"});
};

auto tHlsl = test("FragmentOutputCodegen/hlslDeclaresASvTargetPerTarget") = []
{
    auto hlsl = emitHlsl(GBufferShader {}.builder.graph());

    checkAll(hlsl,
             {"struct FragmentOut\n{\n"
              "    float4 color : SV_Target;\n"
              "    float color1 : SV_Target1;\n"
              "    uint color2 : SV_Target2;\n"
              "    int4 color3 : SV_Target3;\n"
              "};",
              "FragmentOut fragmentMain(VertexOut input)\n",
              "output.color3 = "});
    checkNone(hlsl, {") : SV_Target"});
};

auto tGlsl = test("FragmentOutputCodegen/glslDeclaresAnOutPerLocation") = []
{
    auto shader = GBufferShader {};
    const auto& graph = shader.builder.graph();
    auto glsl = emitGlsl(graph);

    checkAll(glsl,
             {"layout(location = 0) out vec4 fragColor;\n",
              "layout(location = 1) out float fragColor1;\n",
              "layout(location = 2) out uint fragColor2;\n",
              "layout(location = 3) out ivec4 fragColor3;\n",
              "    fragColor = ",
              "    fragColor1 = ",
              "    fragColor2 = ",
              "    fragColor3 = "});
    expectGlslCompiles(graph);
};

auto tWgsl = test("FragmentOutputCodegen/wgslDeclaresALocationPerTarget") = []
{
    auto wgsl = emitWgsl(GBufferShader {}.builder.graph());

    checkAll(wgsl,
             {"struct FragmentOut\n{\n"
              "    @location(0) color: vec4<f32>,\n"
              "    @location(1) color1: f32,\n"
              "    @location(2) color2: u32,\n"
              "    @location(3) color3: vec4<i32>,\n"
              "}",
              "-> FragmentOut\n",
              "output.color2 = "});
};

auto tDepth = test("FragmentOutputCodegen/aDepthSitsBesideTheTargets") = []
{
    auto shader = GBufferShader {true};
    const auto& graph = shader.builder.graph();

    checkAll(emitMetal(graph),
             {"    int4 color3 [[color(3)]];\n    float depth [[depth(any)]];\n",
              "output.depth = "});
    checkAll(emitHlsl(graph),
             {"    int4 color3 : SV_Target3;\n    float depth : SV_Depth;\n"});
    checkAll(emitGlsl(graph), {"    fragColor3 = ", "gl_FragDepth = "});
    checkAll(emitWgsl(graph),
             {"    @location(3) color3: vec4<i32>,\n"
              "    @builtin(frag_depth) depth: f32,\n"});
    expectGlslCompiles(graph);
};

auto tGap = test("FragmentOutputCodegen/anUnwrittenTargetIsLeftOut") = []
{
    auto shader = GapShader {};
    const auto& graph = shader.builder.graph();

    check(graph.fragmentOutputCount() == 3);
    check(graph.fragmentOutput(1).node < 0);

    auto metal = emitMetal(graph);
    checkAll(metal, {"float4 color [[color(0)]];", "float2 color2 [[color(2)]];"});
    checkNone(metal, {"color1"});

    auto hlsl = emitHlsl(graph);
    checkAll(hlsl, {"float2 color2 : SV_Target2;"});
    checkNone(hlsl, {"color1", "SV_Target1"});

    auto glsl = emitGlsl(graph);
    checkAll(glsl, {"layout(location = 2) out vec2 fragColor2;"});
    checkNone(glsl, {"fragColor1", "location = 1) out"});
    expectGlslCompiles(graph);

    auto wgsl = emitWgsl(graph);
    checkAll(wgsl, {"@location(2) color2: vec2<f32>,"});
    checkNone(wgsl, {"@location(1) color1"});
};

auto tIdOnly =
    test("FragmentOutputCodegen/anIntegerFirstTargetGoesThroughTheStruct") = []
{
    auto shader = IdOnlyShader {};
    const auto& graph = shader.builder.graph();

    checkAll(
        emitMetal(graph),
        {"    uint color [[color(0)]];\n", "fragment FragmentOut fragmentMain("});
    checkAll(emitHlsl(graph), {"    uint color : SV_Target;\n"});
    checkAll(emitGlsl(graph), {"layout(location = 0) out uint fragColor;\n"});
    checkAll(emitWgsl(graph), {"    @location(0) color: u32,\n"});
    expectGlslCompiles(graph);
};

auto tSingle = test("FragmentOutputCodegen/oneColourIsStillReturnedBare") = []
{
    auto builder = ShaderBuilder {};
    auto position = builder.vertexInput<Float2>();
    builder.position(float4(position, 0.f, 1.f));
    builder.fragment(float4(position, 0.f, 1.f));

    const auto& graph = builder.graph();
    check(graph.fragmentOutputCount() == 1);

    auto metal = emitMetal(graph);
    checkAll(metal, {"fragment float4 fragmentMain("});
    checkNone(metal, {"FragmentOut", "[[color("});

    auto hlsl = emitHlsl(graph);
    checkAll(hlsl, {"float4 fragmentMain(VertexOut input) : SV_Target"});
    checkNone(hlsl, {"FragmentOut"});

    checkAll(emitGlsl(graph), {"layout(location = 0) out vec4 fragColor;\n"});
    checkNone(emitGlsl(graph), {"fragColor1"});

    auto wgsl = emitWgsl(graph);
    checkAll(wgsl, {"-> @location(0) vec4<f32>"});
    checkNone(wgsl, {"FragmentOut"});
};

auto tEarly = test("FragmentOutputCodegen/anEarlyReturnWritesEveryTarget") = []
{
    auto shader = EarlyReturnShader {};
    const auto& graph = shader.builder.graph();

    auto metal = emitMetal(graph);
    check(occurrences(metal, "output.color1 = ") == 2, metal);
    check(occurrences(metal, "output.color = ") == 2, metal);

    auto hlsl = emitHlsl(graph);
    check(occurrences(hlsl, "output.color1 = ") == 2, hlsl);

    auto glsl = emitGlsl(graph);
    check(occurrences(glsl, "fragColor1 = ") == 2, glsl);
    check(occurrences(glsl, "fragColor = ") == 2, glsl);
    expectGlslCompiles(graph);

    auto wgsl = emitWgsl(graph);
    check(occurrences(wgsl, "output.color1 = ") == 2, wgsl);
};

auto tProgram = test("FragmentOutputCodegen/aProgramWritesTargetsBySetFragment") = []
{
    auto program = TwoTargetProgram {};
    const auto& graph = program.graph();

    check(graph.fragmentOutputCount() == 2);
    check(graph.fragmentOutput(0).type == ValueType::Float4);
    check(graph.fragmentOutput(1).type == ValueType::UInt);

    checkAll(
        emitMetal(graph),
        {"    float4 color [[color(0)]];\n", "    uint color1 [[color(1)]];\n"});
    checkAll(emitHlsl(graph), {"    uint color1 : SV_Target1;\n"});
    checkAll(emitGlsl(graph), {"layout(location = 1) out uint fragColor1;\n"});
    checkAll(emitWgsl(graph), {"    @location(1) color1: u32,\n"});
    expectGlslCompiles(graph);
};

auto tTypes =
    test("FragmentOutputCodegen/onlyNumericScalarsAndVectorsAreOutputs") = []
{
    static_assert(FragmentOutputValue<Float>);
    static_assert(FragmentOutputValue<Float4>);
    static_assert(FragmentOutputValue<UInt>);
    static_assert(FragmentOutputValue<Int3>);
    static_assert(FragmentOutputValue<Uniform<UInt4>>);
    static_assert(!FragmentOutputValue<Bool>);
    static_assert(!FragmentOutputValue<Half4>);
    static_assert(!FragmentOutputValue<Float4x4>);

    check(isFragmentOutputType(ValueType::UInt2));
    check(!isFragmentOutputType(ValueType::Bool4));
    check(!isFragmentOutputType(ValueType::Float3x3));
};
} // namespace FragmentOutputCodegenTests
