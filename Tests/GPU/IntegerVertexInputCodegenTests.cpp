#include "CodegenCommon.h"

#include <eacp/GPU/Codegen/PackedVertex.h>

#include <type_traits>

// Integer vertex attributes: a UInt4 or an Int4 input is declared as an integer
// in every dialect and laid out as an integer format, never as the Float4 a
// float input defaults to. D3D12 and Vulkan leave an integer format feeding a
// float input undefined, so the declaration and the format have to agree. What
// the hardware reads through them is VertexFormatTests' business.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace IntegerVertexInputCodegenTests
{
namespace
{
struct JointShader
{
    JointShader()
    {
        auto position = builder.vertexInput<Float2>();
        auto joints = builder.vertexInput<UInt4>();
        auto offsets = builder.vertexInput<Int4>();

        builder.position(float4(position, 0.f, 1.f));
        builder.fragment(toFloat(builder.varying(joints))
                         + toFloat(builder.varying(offsets)));
    }

    ShaderBuilder builder;
};

struct DirectReadShader
{
    DirectReadShader()
    {
        auto position = builder.vertexInput<Float2>();
        auto joints = builder.vertexInput<UInt4>();

        builder.position(float4(position, 0.f, 1.f));
        builder.fragment(toFloat(joints));
    }

    ShaderBuilder builder;
};
} // namespace

auto tLayout = test("IntegerVertexInput/layoutTakesIntegerFormats") = []
{
    auto shader = JointShader {}.builder.build();
    const auto& layout = shader.vertexLayout;

    check(layout.attributes.size() == 3);
    check(layout.attributes[0].format == VertexFormat::Float2);
    check(layout.attributes[1].format == VertexFormat::UInt4);
    check(layout.attributes[1].offset == 8);
    check(layout.attributes[2].format == VertexFormat::Int4);
    check(layout.attributes[2].offset == 24);
    check(layout.stride == 40);
};

auto tFormats = test("IntegerVertexInput/everyIntegerTypeHasAnIntegerFormat") = []
{
    check(toVertexFormat(ValueType::UInt) == VertexFormat::UInt);
    check(toVertexFormat(ValueType::UInt2) == VertexFormat::UInt2);
    check(toVertexFormat(ValueType::UInt3) == VertexFormat::UInt3);
    check(toVertexFormat(ValueType::UInt4) == VertexFormat::UInt4);
    check(toVertexFormat(ValueType::Int) == VertexFormat::Int);
    check(toVertexFormat(ValueType::Int2) == VertexFormat::Int2);
    check(toVertexFormat(ValueType::Int3) == VertexFormat::Int3);
    check(toVertexFormat(ValueType::Int4) == VertexFormat::Int4);
    check(toVertexFormat(ValueType::Float4) == VertexFormat::Float4);

    for (auto type: {ValueType::UInt, ValueType::Int3, ValueType::UInt4})
        check(isIntegerVertexFormat(toVertexFormat(type)));
};

auto tPacked = test("IntegerVertexInput/packedTypesReadAsUInt4") = []
{
    static_assert(std::is_same_v<UInt8x4::ShaderValue, UInt4>);
    static_assert(std::is_same_v<UInt16x4::ShaderValue, UInt4>);
    static_assert(std::is_same_v<UInt32x4::ShaderValue, UInt4>);
    static_assert(sizeof(UInt8x4) == 4);
    static_assert(sizeof(UInt16x4) == 8);
    static_assert(sizeof(UInt32x4) == 16);

    check(UInt8x4::vertexFormat == VertexFormat::UByte4);
    check(UInt16x4::vertexFormat == VertexFormat::UShort4);
    check(UInt32x4::vertexFormat == VertexFormat::UInt4);

    for (auto format:
         {UInt8x4::vertexFormat, UInt16x4::vertexFormat, UInt32x4::vertexFormat})
        check(isIntegerVertexFormat(format));
};

auto tMetal = test("IntegerVertexInput/metalDeclaresIntegerAttributes") = []
{
    auto shader = JointShader {};
    auto metal = emitMetal(shader.builder.graph());

    checkAll(metal,
             {"float2 a0 [[attribute(0)]];",
              "uint4 a1 [[attribute(1)]];",
              "int4 a2 [[attribute(2)]];"});
    checkNone(metal, {"float4 a1", "float4 a2"});
};

auto tHlsl = test("IntegerVertexInput/hlslDeclaresIntegerAttributes") = []
{
    auto shader = JointShader {};
    auto hlsl = emitHlsl(shader.builder.graph());

    checkAll(
        hlsl,
        {"float2 a0 : TEXCOORD0;", "uint4 a1 : TEXCOORD1;", "int4 a2 : TEXCOORD2;"});
    checkNone(hlsl, {"float4 a1", "float4 a2"});
};

auto tGlsl = test("IntegerVertexInput/glslDeclaresIntegerAttributes") = []
{
    auto shader = JointShader {};
    auto glsl = emitGlsl(shader.builder.graph());

    checkAll(glsl,
             {"layout(location = 0) in vec2 attr0;",
              "layout(location = 1) in uvec4 attr1;",
              "layout(location = 2) in ivec4 attr2;"});
    expectGlslCompiles(shader.builder.graph());
};

auto tWgsl = test("IntegerVertexInput/wgslDeclaresIntegerAttributes") = []
{
    auto shader = JointShader {};
    auto wgsl = emitWgsl(shader.builder.graph());

    checkAll(wgsl,
             {"@location(0) a0: vec2<f32>,",
              "@location(1) a1: vec4<u32>,",
              "@location(2) a2: vec4<i32>,"});
};

auto tDirect = test("IntegerVertexInput/aFragmentReadCarriesTheAttributeFlat") = []
{
    auto shader = DirectReadShader {};
    const auto& graph = shader.builder.graph();

    checkAll(emitMetal(graph), {"uint4 a1 [[attribute(1)]];", "[[flat]]"});
    checkAll(emitHlsl(graph), {"uint4 a1 : TEXCOORD1;", "nointerpolation"});
    checkAll(emitGlsl(graph), {"in uvec4 attr1;", "flat out uvec4"});
    checkAll(emitWgsl(graph), {"a1: vec4<u32>,", "@interpolate(flat"});
    expectGlslCompiles(graph);
};
} // namespace IntegerVertexInputCodegenTests
