#include "CodegenCommon.h"

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace
{
// The triangle shader, authored in pure C++ via the EDSL. Mirrors the
// TriangleGen demo so the tests cover the exact path an app takes.
GeneratedShader makeTriangleShader()
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto color = builder.vertexInput<Float3>();
    auto varyingColor = builder.varying(color);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(varyingColor, 1.0f));

    return builder.build();
}

// Derives the MSL uniform-block declaration string from the runtime constant
// that the emitter uses (RenderPass::uniformBase / ComputePass::uniformBase).
// Bumping the constant flows into both the emitter's output and the tests'
// expectation - one source of truth, no drift.
std::string uniformDecl(int base)
{
    return Strings::format("constant Uniforms& uniforms [[buffer({})]]", base);
}

int countOccurrences(const std::string& haystack, const std::string& needle)
{
    auto count = 0;

    for (auto found = haystack.find(needle); found != std::string::npos;
         found = haystack.find(needle, found + needle.size()))
        ++count;

    return count;
}

struct Dialect
{
    std::string source;
    bool glsl = false;

    const char* spell(ValueType type) const
    {
        return glsl ? glslTypeName(type) : typeName(type);
    }

    std::string varying(int index) const
    {
        return Strings::concat(glsl ? "vary" : "input.v", index);
    }

    std::string attribute(int index) const
    {
        return Strings::concat(glsl ? "attr" : "input.a", index);
    }

    std::string fragmentStage() const
    {
        return glsl ? "#ifdef EACP_FRAGMENT" : "fragmentMain";
    }
};

Vector<Dialect> everyDialect(const ShaderGraph& graph)
{
    auto dialects = Vector<Dialect> {};
    dialects.add(Dialect {emitMetal(graph), false});
    dialects.add(Dialect {emitHlsl(graph), false});
    dialects.add(Dialect {emitGlsl(graph), true});
    return dialects;
}
} // namespace

// The generated vertex layout is derived from the same input declarations that
// produce the shader source, so it cannot drift from the shader. Pure logic, no
// GPU device required.
auto tCodegenLayout = test("GPU/codegenVertexLayout") = []
{
    auto shader = makeTriangleShader();
    const auto& layout = shader.vertexLayout;

    check(layout.attributes.size() == 2);
    check(layout.attributes[0].format == VertexFormat::Float2);
    check(layout.attributes[0].offset == 0);
    check(layout.attributes[1].format == VertexFormat::Float3);
    check(layout.attributes[1].offset == (int) (sizeof(float) * 2));
    check(layout.stride == (int) (sizeof(float) * 5));

    check(shader.source.vertexEntry == "vertexMain");
    check(shader.source.fragmentEntry == "fragmentMain");
};

// Picking the wrong dialect is invisible in the text until a compiler sees it.
auto tCodegenNativeSourceBackend = test("GPU/codegenNativeSourceBackend") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto color = builder.vertexInput<Float3>();
    auto varyingColor = builder.varying(color);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(varyingColor, 1.0f));

    auto shader = builder.build();
    const auto& graph = builder.graph();

    if constexpr (Platform::isWeb())
    {
        check(shader.source.backend == ShaderBackend::WebGPU);
        check(shader.source.source == emitWgsl(graph));
    }
    else if constexpr (Platform::isLinuxFamily())
    {
        check(shader.source.backend == ShaderBackend::Vulkan);
        check(shader.source.source == emitGlsl(graph));
    }
    else if constexpr (Platform::isWindows())
    {
        check(shader.source.backend == ShaderBackend::DirectX);
        check(shader.source.source == emitHlsl(graph));
    }
    else
    {
        check(shader.source.backend == ShaderBackend::Metal);
        check(shader.source.source == emitMetal(graph));
    }

    expectGlslCompiles(graph);
};

// One IR emits both backends; assert each carries its backend-specific binding
// syntax. Pure string generation, runs on any host.
auto tCodegenEmitsBothBackends = test("GPU/codegenEmitsBothBackends") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto color = builder.vertexInput<Float3>();
    auto varyingColor = builder.varying(color);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(varyingColor, 1.0f));

    auto metal = emitMetal(builder.graph());
    auto hlsl = emitHlsl(builder.graph());

    check(contains(metal, "[[attribute(0)]]"));
    check(contains(metal, "[[position]]"));
    check(contains(metal, "vertex VertexOut vertexMain"));
    check(contains(metal, "fragment float4 fragmentMain"));

    check(contains(hlsl, "TEXCOORD0"));
    check(contains(hlsl, "SV_Position"));
    check(contains(hlsl, "SV_Target"));

    auto glsl = emitGlsl(builder.graph());
    check(glsl.rfind("#version 450\n", 0) == 0);
    check(contains(glsl, "#ifdef EACP_VERTEX\n"));
    check(contains(glsl, "#ifdef EACP_FRAGMENT\n"));
    check(countOccurrences(glsl, "void main()") == 2);
    check(countOccurrences(glsl, "#endif") == 2);
    check(contains(glsl, "layout(location = 0) in vec2 attr0;"));
    check(contains(glsl, "layout(location = 1) in vec3 attr1;"));
    check(contains(glsl, "layout(location = 0) out vec3 vary0;"));
    check(contains(glsl, "layout(location = 0) in vec3 vary0;"));
    check(contains(glsl, "layout(location = 0) out vec4 fragColor;"));
    check(contains(glsl, "    gl_Position = vec4(attr0, 0.0, 1.0);"));
    check(contains(glsl, "    fragColor = vec4(vary0, 1.0);"));

    // `input` and `output` are reserved words in GLSL.
    check(!contains(glsl, "input"));
    check(!contains(glsl, "output"));

    expectGlslCompiles(builder.graph());
};

// The wrapper compiles the same string once per stage macro, so a declaration
// on the wrong side of a guard goes missing or is declared twice.
auto tCodegenGlslStagePartition = test("GPU/codegenGlslStagePartition") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto uv = builder.vertexInput<Float2>();
    auto image = builder.texture();
    auto data = builder.inputBuffer();
    auto scale = builder.uniform<Float>();
    auto record = builder.uniform<UInt>();
    auto varyingUv = builder.varying(uv);

    builder.position(float4(position * scale, 0.0f, 1.0f));
    builder.fragment(sample(image, varyingUv) * data[record]);

    auto glsl = emitGlsl(builder.graph());

    auto vertexAt = glsl.find("#ifdef EACP_VERTEX");
    auto fragmentAt = glsl.find("#ifdef EACP_FRAGMENT");

    check(vertexAt != std::string::npos);
    check(vertexAt < fragmentAt);

    check(glsl.find("uniform Uniforms") < vertexAt);
    check(glsl.find("uniform sampler2D texture0;") < vertexAt);
    check(glsl.find("buffer Buffer0") < vertexAt);

    check(vertexAt < glsl.find("in vec2 attr0;"));
    check(glsl.find("in vec2 attr0;") < fragmentAt);
    check(vertexAt < glsl.find("out vec2 vary0;"));
    check(glsl.find("out vec2 vary0;") < fragmentAt);
    check(fragmentAt < glsl.find("in vec2 vary0;"));
    check(fragmentAt < glsl.find("out vec4 fragColor;"));

    check(countOccurrences(glsl, "layout(location = 0) out vec2 vary0;") == 1);
    check(countOccurrences(glsl, "layout(location = 0) in vec2 vary0;") == 1);

    expectGlslCompiles(builder.graph());
};

// Without promotion, every dialect names an identifier the fragment stage lacks.
auto tCodegenPromotedAttribute = test("GPU/codegenPromotedAttributeVarying") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto tint = builder.vertexInput<Float3>();

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(tint, position.x()));

    for (const auto& dialect: everyDialect(builder.graph()))
    {
        auto fragment =
            dialect.source.substr(dialect.source.find(dialect.fragmentStage()));

        check(contains(fragment,
                       "(" + dialect.varying(1) + ", (" + dialect.varying(0)
                           + ").x)"));

        check(!contains(fragment, dialect.attribute(0)));
        check(!contains(fragment, dialect.attribute(1)));
    }

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "    float2 v0;\n    float3 v1;\n"));
    check(contains(metal, "    output.v0 = input.a0;\n    output.v1 = input.a1;\n"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl,
                   "    float2 v0 : TEXCOORD0;\n"
                   "    float3 v1 : TEXCOORD1;\n"));
    check(contains(hlsl, "    output.v0 = input.a0;\n    output.v1 = input.a1;\n"));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl,
                   "layout(location = 0) out vec2 vary0;\n"
                   "layout(location = 1) out vec3 vary1;\n"));
    check(contains(glsl,
                   "layout(location = 0) in vec2 vary0;\n"
                   "layout(location = 1) in vec3 vary1;\n"));
    check(contains(glsl, "    vary0 = attr0;\n    vary1 = attr1;\n"));

    expectGlslCompiles(builder.graph());
};

auto tCodegenPromotedAttributeReuse =
    test("GPU/codegenPromotedAttributeReusesVarying") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto uv = builder.vertexInput<Float2>();
    auto declared = builder.varying(uv);

    builder.position(float4(position, 0.0f, 1.0f));

    builder.fragment(float4(uv, position.x(), declared.y()));

    auto glsl = emitGlsl(builder.graph());

    check(contains(glsl,
                   "layout(location = 0) out vec2 vary0;\n"
                   "layout(location = 1) out vec2 vary1;\n"));
    check(!contains(glsl, "vary2"));
    check(contains(glsl, "    vary0 = attr1;\n    vary1 = attr0;\n"));
    check(contains(glsl, "    fragColor = vec4(vary0, (vary1).x, (vary0).y);\n"));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "    float2 v0;\n    float2 v1;\n"));
    check(!contains(metal, "output.v2"));
    check(contains(metal, "    output.v0 = input.a1;\n    output.v1 = input.a0;\n"));

    check(contains(emitHlsl(builder.graph()),
                   "    float2 v0 : TEXCOORD0;\n"
                   "    float2 v1 : TEXCOORD1;\n"));

    expectGlslCompiles(builder.graph());
};

// GLSL rejects a non-flat integer stage input outright, HLSL wants
// nointerpolation and MSL [[flat]]. A float varying carries none of the three.
auto tCodegenFlatIntegerVarying = test("GPU/codegenFlatIntegerVarying") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto tile = builder.varying(toInt(position.x() * 8.0f));
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(toFloat(tile) * 0.125f, carried, 1.0f));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "    int v0 [[flat]];\n"));
    check(contains(metal, "    float2 v1;\n"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "    nointerpolation int v0 : TEXCOORD0;\n"));
    check(contains(hlsl, "    float2 v1 : TEXCOORD1;\n"));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "layout(location = 0) flat out int vary0;\n"));
    check(contains(glsl, "layout(location = 0) flat in int vary0;\n"));
    check(contains(glsl, "layout(location = 1) out vec2 vary1;\n"));
    check(!contains(glsl, "flat out vec2"));

    expectGlslCompiles(builder.graph());
};

// A kernel has one entry point, so it carries no stage macro at all.
auto tCodegenGlslComputeHasNoStageMacro =
    test("GPU/codegenGlslComputeHasNoStageMacro") = []
{
    auto builder = ShaderBuilder {};

    auto output = builder.outputBuffer();
    auto gid = builder.threadId();

    builder.write(output, gid, toFloat(gid));

    auto glsl = emitGlsl(builder.graph());
    check(glsl.rfind("#version 450\n", 0) == 0);
    check(!contains(glsl, "#ifdef"));
    check(!contains(glsl, "#endif"));
    check(countOccurrences(glsl, "void main()") == 1);
    check(contains(glsl,
                   Strings::format("layout(local_size_x = {}, local_size_y = 1, "
                                   "local_size_z = 1) in;",
                                   ComputePass::threadGroupWidth)));
    check(contains(glsl, "    uint gid = gl_GlobalInvocationID.x;"));

    auto grid = ShaderBuilder {};
    auto gridOutput = grid.outputBuffer();
    auto p = grid.threadPosition();
    grid.write(gridOutput, p.y * 16u + p.x, toFloat(p.x));

    auto twoD = emitGlsl(grid.graph());
    check(contains(twoD,
                   Strings::format("layout(local_size_x = {0}, local_size_y = {0}, "
                                   "local_size_z = 1) in;",
                                   ComputePass::threadGroupSize2D)));
    check(contains(twoD, "    uvec2 gid = gl_GlobalInvocationID.xy;"));

    expectGlslCompiles(builder.graph());
    expectGlslCompiles(grid.graph());
};

auto tCodegenGlslBindings = test("GPU/codegenGlslBindings") = []
{
    auto render = ShaderBuilder {};

    auto position = render.vertexInput<Float2>();
    auto uv = render.vertexInput<Float2>();
    auto first = render.texture();
    auto second = render.texture();
    auto palette = render.inputBuffer();
    auto tint = render.uniform<Float4>();
    auto record = render.uniform<UInt>();
    auto varyingUv = render.varying(uv);

    render.position(float4(position, 0.0f, 1.0f));
    render.fragment(sample(first, varyingUv) * sample(second, varyingUv) * tint
                    * palette[record]);

    auto glsl = emitGlsl(render.graph());

    check(contains(glsl,
                   Strings::format("layout(std140, set = 0, binding = {}) uniform "
                                   "Uniforms",
                                   vulkanUniformBinding)));

    for (auto slot = 0; slot < 2; ++slot)
        check(contains(glsl,
                       Strings::format("layout(set = 0, binding = {}) uniform "
                                       "sampler2D texture{};",
                                       vulkanTextureBinding(slot),
                                       slot)));

    check(contains(glsl,
                   Strings::format("layout(std430, set = 0, binding = {}) readonly "
                                   "buffer",
                                   vulkanBufferBinding(0))));

    check(!contains(glsl, "samplerConfig"));

    // A kernel binds at the Metal indices instead.
    auto compute = ShaderBuilder {};

    auto input = compute.inputBuffer();
    auto output = compute.outputBuffer();
    auto image = compute.texture();
    auto target = compute.writableTexture();
    auto p = compute.threadPosition();

    compute.write(target,
                  p.x,
                  p.y,
                  sample(image, float2(toFloat(p.x), toFloat(p.y))) * input[p.x]);
    compute.write(output, p.x, toFloat(p.y));

    auto kernel = emitGlsl(compute.graph());

    check(contains(kernel,
                   Strings::format("layout(std140, set = 0, binding = {}) uniform "
                                   "Uniforms",
                                   vulkanComputeUniformBinding)));
    check(contains(kernel,
                   Strings::format("layout(std430, set = 0, binding = {}) readonly "
                                   "buffer Buffer0",
                                   vulkanComputeBufferBinding(0))));
    check(contains(kernel,
                   Strings::format("layout(std430, set = 0, binding = {}) buffer "
                                   "Buffer1",
                                   vulkanComputeBufferBinding(1))));
    check(contains(kernel,
                   Strings::format("layout(set = 0, binding = {}) uniform "
                                   "sampler2D texture0;",
                                   vulkanComputeTextureBinding(0))));
    check(contains(kernel,
                   Strings::format("layout(set = 0, binding = {}) uniform "
                                   "writeonly image2D texture1;",
                                   vulkanComputeTextureBinding(1))));

    check(vulkanTextureBinding(maxTextureSlots - 1) < vulkanBufferBinding(0));

    expectGlslCompiles(render.graph());
    expectGlslCompiles(compute.graph());
};

// A uniform<>() declaration adds a uniform block bound per-frame, and sin/cos
// are emitted as builtin calls. Built inline (like codegenEmitsBothBackends) so
// both backends can be inspected headlessly. Pure string generation.
auto tCodegenUniformEmits = test("GPU/codegenUniformEmits") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto color = builder.vertexInput<Float3>();
    auto angle = builder.uniform<Float>();
    auto varyingColor = builder.varying(color);

    auto c = cos(angle);
    auto s = sin(angle);
    auto px = position.x();
    auto py = position.y();
    builder.position(float4(float2(px * c - py * s, px * s + py * c), 0.0f, 1.0f));
    builder.fragment(float4(varyingColor, 1.0f));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "struct Uniforms"));
    check(contains(metal, uniformDecl(RenderPass::uniformBase)));
    check(contains(metal, "cos(uniforms.u0)"));
    check(contains(metal, "sin(uniforms.u0)"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "cbuffer UniformsCB : register(b0)"));
    check(contains(hlsl, "cos(uniforms.u0)"));
    check(contains(hlsl, "sin(uniforms.u0)"));

    // The GLSL block's instance name keeps "uniforms.u0" the one spelling.
    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl,
                   Strings::concat("layout(std140, set = 0, binding = ",
                                   vulkanUniformBinding,
                                   ") uniform Uniforms\n{\n    float u0;\n} "
                                   "uniforms;")));
    check(contains(glsl, "cos(uniforms.u0)"));
    check(contains(glsl, "sin(uniforms.u0)"));

    // The plain triangle declares no uniforms, so no block is emitted.
    auto plain = makeTriangleShader();
    check(!contains(plain.source.source, "Uniforms"));

    expectGlslCompiles(builder.graph());
};

// HLSL cbuffer packing only forbids straddling a 16-byte register, while the
// CPU block follows MSL struct alignment (a vec3 aligns to 16). A scalar
// followed by a vector is where they disagree: HLSL would pack the float3 at
// offset 4, the CPU writes it at 16, so the emitter must pad the cbuffer
// struct up to the CPU offsets.
auto tCodegenCbufferPadding = test("GPU/codegenHlslCbufferPadding") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto brightness = builder.uniform<Float>();
    auto tint = builder.uniform<Float3>();

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(tint * brightness, 1.0f));

    // One pad moves the float3 to offset 8, where the no-straddle rule bumps it
    // the rest of the way to 16; the emitter pads minimally and lets the rule
    // finish the job.
    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl,
                   "    float u0;\n"
                   "    float pad0;\n"
                   "    float3 u1;\n"));

    // MSL aligns the vec3 to 16 natively, so its struct needs no padding.
    auto metal = emitMetal(builder.graph());
    check(!contains(metal, "pad"));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "    float u0;\n    vec3 u1;\n"));
    check(!contains(glsl, "pad"));

    expectGlslCompiles(builder.graph());
};

// std140 gives a vec3 twelve bytes where MSL gives it sixteen, so a scalar
// after one needs a pad - the mirror image of the HLSL case above.
auto tCodegenStd140Padding = test("GPU/codegenGlslStd140Padding") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto tint = builder.uniform<Float3>();
    auto fade = builder.uniform<Float>();

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(tint * fade, 1.0f));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl,
                   "    vec3 u0;\n"
                   "    float pad0;\n"
                   "    float u1;\n"));

    check(!contains(emitMetal(builder.graph()), "pad"));
    check(contains(emitHlsl(builder.graph()),
                   "    float3 u0;\n"
                   "    float pad0;\n"
                   "    float u1;\n"));

    auto types = Vector<ValueType> {};
    types.add(ValueType::Float3);
    types.add(ValueType::Float);

    auto offsets = uniformOffsets(types);
    check(offsets[0] == 0);
    check(offsets[1] == 16);
    check(std140PackedOffset(byteSize(ValueType::Float3), ValueType::Float) == 12);
    check(std140PackedOffset(16, ValueType::Float) == 16);

    expectGlslCompiles(builder.graph());
};

// std140 gives a block a base alignment of sixteen where the CPU stops at its
// widest member; a range shorter than the declared block fails validation.
auto tCodegenStd140BlockSize = test("GPU/codegenGlslStd140BlockSize") = []
{
    auto typesOf = [](std::initializer_list<ValueType> list)
    {
        auto types = Vector<ValueType> {};

        for (auto type: list)
            types.add(type);

        return types;
    };

    check(uniformBlockSize(typesOf({ValueType::Float, ValueType::Float})) == 8);
    check(std140BlockSize(typesOf({ValueType::Float, ValueType::Float})) == 16);

    check(uniformBlockSize(typesOf({ValueType::Float, ValueType::Float2})) == 16);
    check(std140BlockSize(typesOf({ValueType::Float, ValueType::Float2})) == 16);

    check(uniformBlockSize(typesOf({ValueType::Float3, ValueType::Float})) == 32);
    check(std140BlockSize(typesOf({ValueType::Float3, ValueType::Float})) == 32);

    check(uniformBlockSize(typesOf({ValueType::Float4x4, ValueType::Float})) == 80);
    check(std140BlockSize(typesOf({ValueType::Float4x4, ValueType::Float})) == 80);

    check(uniformBlockSize(Vector<ValueType> {}) == 0);
    check(std140BlockSize(Vector<ValueType> {}) == 0);

    auto types = typesOf({ValueType::Float2, ValueType::Float4});
    auto offsets = uniformOffsets(types);
    check(offsets[1] == 16);
    check(uniformBlockSize(types) == 32);
    check(std140BlockSize(types) == 32);
};

// A float2 after a float packs at 4 in HLSL but at 8 on the CPU side, so it
// pads by one scalar; vector-only blocks land identically under both rule sets
// and stay pad-free.
auto tCodegenCbufferPaddingFloat2 = test("GPU/codegenHlslCbufferPaddingFloat2") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto brightness = builder.uniform<Float>();
    auto offset = builder.uniform<Float2>();

    builder.position(float4(position + offset, 0.0f, 1.0f));
    builder.fragment(
        float4(position.x(), position.y(), brightness, builder.constant(1.0f)));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl,
                   "    float u0;\n"
                   "    float pad0;\n"
                   "    float2 u1;\n"));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "    float u0;\n    vec2 u1;\n"));
    check(!contains(glsl, "pad"));

    auto vectors = ShaderBuilder {};
    auto vectorPosition = vectors.vertexInput<Float2>();
    auto viewport = vectors.uniform<Float2>();
    auto color = vectors.uniform<Float4>();

    vectors.position(float4(vectorPosition + viewport, 0.0f, 1.0f));
    vectors.fragment(color);

    check(!contains(emitHlsl(vectors.graph()), "pad"));
    check(!contains(emitGlsl(vectors.graph()), "pad"));

    expectGlslCompiles(builder.graph());
    expectGlslCompiles(vectors.graph());
};

// Unary minus and float literal operands record IR nodes directly, with no
// constant() wrapping at the call site. Pure string generation.
auto tCodegenOperatorSugar = test("GPU/codegenOperatorSugar") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto x = position.x();

    builder.position(float4(float2(-x * 2.0f, 1.0f - x), 0.0f, 1.0f));
    builder.fragment(float4(float3(x, x, x), 1.0f));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "(-((input.a0).x))"));
    check(contains(metal, " * 2.0)"));
    check(contains(metal, "(1.0 - (input.a0).x)"));

    expectGlslCompiles(builder.graph());
};

// Negating a negative constant emits nested parentheses, not a pre-decrement:
// rotateX(-72 degrees) bakes sin() as a negative literal and then negates it.
auto tCodegenNegatedNegative = test("GPU/codegenNegatedNegativeConstant") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto negated = -builder.constant(-0.5f);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(float2(negated, negated), float2(negated, negated)));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "(-(-0.5))"));
    check(!contains(metal, "--"));

    expectGlslCompiles(builder.graph());
};

// An operation referenced more than once is hoisted into a named local and
// computed once per stage, so generated source stays linear in the graph size
// instead of re-inlining shared subtrees at every use. Leaf reads stay inline.
auto tCodegenSharedSubexpressions = test("GPU/codegenSharedSubexpressions") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto color = builder.vertexInput<Float3>();
    auto angle = builder.uniform<Float>();
    auto varyingColor = builder.varying(color);

    // cos/sin each feed both rotated components: one local each in the vertex
    // stage.
    auto c = cos(angle);
    auto s = sin(angle);
    auto px = position.x();
    auto py = position.y();
    builder.position(float4(float2(px * c - py * s, px * s + py * c), 0.0f, 1.0f));

    // normalize() feeds both the colour and its scale: one local in the
    // fragment stage.
    auto unit = normalize(varyingColor);
    builder.fragment(float4(unit * length(unit), 1.0f));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "    float t0 = cos(uniforms.u0);\n"));
    check(contains(metal, "    float t1 = sin(uniforms.u0);\n"));
    check(countOccurrences(metal, "cos(") == 1);
    check(countOccurrences(metal, "sin(") == 1);

    check(contains(metal, "    float3 t0 = normalize(input.v0);\n"));
    check(countOccurrences(metal, "normalize(") == 1);
    check(contains(metal, "length(t0)"));

    auto hlsl = emitHlsl(builder.graph());
    check(countOccurrences(hlsl, "cos(") == 1);
    check(countOccurrences(hlsl, "sin(") == 1);
    check(countOccurrences(hlsl, "normalize(") == 1);

    expectGlslCompiles(builder.graph());
};

// Intrinsics carry the canonical MSL name and translate where HLSL spells
// differently: fract -> frac, mix -> lerp; the rest are shared. Pure string
// generation.
auto tCodegenIntrinsicNames = test("GPU/codegenIntrinsicNames") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto color = builder.vertexInput<Float3>();
    auto varyingColor = builder.varying(color);

    builder.position(float4(position, 0.0f, 1.0f));

    auto t = fract(varyingColor.x());
    auto shaped = smoothstep(0.0f, 1.0f, t);
    auto tinted = mix(varyingColor, normalize(varyingColor), shaped);
    auto lit = clamp(tinted * abs(varyingColor.y()), 0.0f, 1.0f);
    builder.fragment(float4(lit, 1.0f));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "fract("));
    check(contains(metal, "mix("));
    check(contains(metal, "smoothstep(0.0, 1.0, "));
    check(contains(metal, "clamp("));
    check(contains(metal, "abs("));
    check(contains(metal, "normalize("));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "frac("));
    check(contains(hlsl, "lerp("));
    check(contains(hlsl, "smoothstep("));
    check(!contains(hlsl, "fract("));
    check(!contains(hlsl, "mix("));

    // The canonical names are GLSL's own; HLSL is the odd one out here.
    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "fract("));
    check(contains(glsl, "mix("));
    check(contains(glsl, "smoothstep(0.0, 1.0, "));
    check(contains(glsl, "clamp("));
    check(!contains(glsl, "frac(("));
    check(!contains(glsl, "lerp("));

    expectGlslCompiles(builder.graph());
};

// A literal wherever the language takes one. Every intrinsic used to come in
// two shapes - one where every argument is a handle, and one where the scalar
// arguments are all literals - and a shader mixes them freely: smoothstep(0.0,
// w, d) has one edge of each, min(0.0, g) puts the literal first, step(d, 0.0)
// puts it second, and mix(0.5, 1.0, h) interpolates between two constants by
// something computed. All of them are legal GLSL and all of them have a
// spelling in both languages under this, so which positions take a literal is
// not something the EDSL should have an opinion about.
//
// What this pins is the position: an anchored literal has to record where it
// was written, since every one of these means something else if it moves.
auto tCodegenLiteralArguments = test("GPU/codegenLiteralArguments") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto width = builder.uniform<Float>();

    builder.position(float4(position, 0.0f, 1.0f));

    auto carried = builder.varying(position);

    auto edge = smoothstep(0.0f, width, length(carried));
    auto lowest = min(0.0f, carried.x());
    auto gate = step(carried.y(), 0.0f);
    auto curve = pow(2.0f, width);
    auto blend = mix(0.5f, 1.0f, edge);
    auto held = clamp(carried.x() + carried.y(), 0.0f, width);
    auto raised = max(-1.0f, carried.y());

    // clamp was the last one still insisting on a handle in front, which no
    // reading of the module would have turned up: it took a corpus, and one
    // shader in it writing clamp(0.02, 2.0, t), which is an odd thing to write
    // and is what GLSL says a shader may.
    auto pinned = clamp(0.02f, 2.0f, width);
    auto bounded = clamp(0.25f, carried.x(), width);

    builder.fragment(
        float4(lowest + gate + pinned, curve * blend, held + bounded, raised));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "smoothstep(0.0, uniforms.u0, "));
    check(contains(metal, "min(0.0, "));
    check(contains(metal, "step((input.v0).y, 0.0)"));
    check(contains(metal, "pow(2.0, uniforms.u0)"));
    check(contains(metal, "mix(0.5, 1.0, "));
    check(contains(metal, ", 0.0, uniforms.u0)"));
    check(contains(metal, "max(-1.0, "));
    check(contains(metal, "clamp(0.02, 2.0, uniforms.u0)"));
    check(contains(metal, "clamp(0.25, (input.v0).x, uniforms.u0)"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "lerp(0.5, 1.0, "));
    check(contains(hlsl, "step((input.v0).y, 0.0)"));
    check(contains(hlsl, "clamp(0.02, 2.0, uniforms.u0)"));

    expectGlslCompiles(builder.graph());
};

// The transcendental, rounding and geometric intrinsics all spell identically
// in both backends; only the screen-space derivatives differ, dfdx/dfdy against
// HLSL's ddx/ddy. Pure string generation.
auto tCodegenTranscendentalNames = test("GPU/codegenTranscendentalNames") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto normal = builder.vertexInput<Float3>();
    auto carried = builder.varying(normal);

    builder.position(float4(position, 0.0f, 1.0f));

    auto angle = atan2(carried.y(), carried.x());
    auto swept = tan(asin(acos(atan(angle))));
    auto falloff = exp(-log(exp2(log2(swept))) * rsqrt(sign(swept) + 2.0f));
    auto edged = ceil(trunc(round(falloff))) + fwidth(falloff) + dfdx(falloff)
                 + dfdy(falloff);
    auto bounced = reflect(carried, normalize(carried))
                   + refract(carried, normalize(carried), 0.5f)
                   + faceforward(carried, carried, carried);

    builder.fragment(float4(bounced * edged, distance(carried, bounced)));

    auto metal = emitMetal(builder.graph());

    for (const auto* name:
         {"atan2(",   "tan(",     "asin(",        "acos(",   "exp(",
          "exp2(",    "log(",     "log2(",        "rsqrt(",  "sign(",
          "ceil(",    "trunc(",   "round(",       "fwidth(", "distance(",
          "reflect(", "refract(", "faceforward(", "dfdx(",   "dfdy("})
        check(contains(metal, name));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "ddx("));
    check(contains(hlsl, "ddy("));
    check(!contains(hlsl, "dfdx("));
    check(!contains(hlsl, "dfdy("));

    // GLSL spells the two-argument arctangent atan, rsqrt inversesqrt, and the
    // two derivatives with a capital F.
    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "dFdx("));
    check(contains(glsl, "dFdy("));
    check(contains(glsl, "inversesqrt("));
    check(!contains(glsl, "dfdx("));
    check(!contains(glsl, "dfdy("));
    check(!contains(glsl, "rsqrt("));
    check(!contains(glsl, "atan2("));

    for (const auto* name: {"tan(",
                            "asin(",
                            "acos(",
                            "atan(",
                            "exp(",
                            "exp2(",
                            "log(",
                            "log2(",
                            "sign(",
                            "ceil(",
                            "trunc(",
                            "round(",
                            "fwidth(",
                            "distance(",
                            "reflect(",
                            "refract(",
                            "faceforward("})
        check(contains(glsl, name));

    expectGlslCompiles(builder.graph());
};

// mod() is the floored modulus, recorded as x - y * floor(x / y) rather than as
// a call: the only modulus either backend offers is fmod(), which truncates, so
// every tile left of the origin would come out mirrored. Pure string
// generation.
auto tCodegenFlooredModulus = test("GPU/codegenFlooredModulus") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto scale = builder.uniform<Float>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(mod(carried, 2.0f), mod(carried.x(), scale), 1.0f));

    auto metal = emitMetal(builder.graph());

    check(contains(metal, "floor("));
    check(!contains(metal, "mod("));

    // The divisor scales the floored quotient before it is subtracted, and the
    // operand order is kept: neither half of this commutes.
    check(contains(metal, " - (2.0 * floor("));
    check(contains(metal, " / 2.0)"));

    expectGlslCompiles(builder.graph());
};

// Every ordering of two and three components has an accessor, so a coordinate
// swap is one Swizzle node rather than a constructor over rebuilt parts. Both
// backends spell the components identically. Pure string generation.
auto tCodegenSwizzleOrderings = test("GPU/codegenSwizzleOrderings") = []
{
    // An accessor is constrained to the widths that can name its components:
    // .zw belongs to a Float4 and is no part of a Float2, while .xxy widens a
    // Float2 the way the shading languages do. The rule is asserted rather than
    // probed with requires() - an unsatisfied constraint on a plain member
    // function is a hard error at the call, which is the diagnostic wanted, but
    // it leaves nothing for a requires-expression to fold to false.
    static_assert(detail::spellableAt(4, "zw"));
    static_assert(detail::spellableAt(2, "yx"));
    static_assert(detail::spellableAt(2, "xxy"));
    static_assert(detail::spellableAt(4, "zyxw"));
    static_assert(!detail::spellableAt(2, "zw"));
    static_assert(!detail::spellableAt(2, "xyz"));
    static_assert(!detail::spellableAt(3, "xyw"));

    static_assert(requires(Float4 value) { value.zw(); });
    static_assert(requires(Float2 value) { value.yx(); });
    static_assert(requires(Float2 value) { value.xxy(); });
    static_assert(requires(Float4 value) { value.zyxw(); });

    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto color = builder.vertexInput<Float4>();
    auto carried = builder.varying(color);

    builder.position(float4(position.yx(), 0.0f, 1.0f));
    builder.fragment(float4(carried.zyx() + carried.wzy(), carried.zw().y())
                     + carried.zyxw());

    auto metal = emitMetal(builder.graph());
    check(contains(metal, ").yx"));
    check(contains(metal, ").zyx"));
    check(contains(metal, ").wzy"));
    check(contains(metal, ").zw"));
    check(contains(metal, ").zyxw"));

    // A four-component swizzle is one node: the source is read once, not
    // rebuilt from four extracted components.
    check(countOccurrences(metal, "input.v0") == 4);

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, ").zyx"));
    check(contains(hlsl, ").zyxw"));

    expectGlslCompiles(builder.graph());
};

// The 2x2 and 3x3 matrices follow the 4x4 in every respect that matters: built
// from columns, multiplied with the * operator on MSL and mul() on HLSL, and
// transposed at construction on HLSL, which fills a matrix from rows. Pure
// string generation.
auto tCodegenSmallMatrices = test("GPU/codegenSmallMatrices") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto normal = builder.vertexInput<Float3>();
    auto angle = builder.uniform<Float>();

    auto rotation =
        float2x2(float2(cos(angle), sin(angle)), float2(-sin(angle), cos(angle)));

    builder.position(float4(rotation * position, 0.0f, 1.0f));

    auto basis = float3x3(builder.varying(normal),
                          float3(0.0f, 1.0f, builder.constant(0.0f)),
                          float3(0.0f, builder.constant(0.0f), 1.0f));

    builder.fragment(float4(basis * (basis * builder.varying(normal)), 1.0f));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "float2x2("));
    check(contains(metal, "float3x3("));
    check(!contains(metal, "transpose("));
    check(!contains(metal, "mul("));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "transpose(float2x2("));
    check(contains(hlsl, "transpose(float3x3("));
    check(contains(hlsl, "mul("));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "mat2("));
    check(contains(glsl, "mat3("));
    check(!contains(glsl, "transpose("));
    check(!contains(glsl, "mul("));
    check(!contains(glsl, "float2x2("));
    check(!contains(glsl, "float3x3("));

    expectGlslCompiles(builder.graph());
};

// transpose() and determinant() are where the small matrices stop being
// write-only. Both backends spell both the same way, and both are right on both
// for the same reason: HLSL holds transposed what MSL holds, so transposing
// each leaves each holding the transpose of the same logical matrix, and a
// determinant is equal for a matrix and its transpose either way.
//
// The check that matters is the HLSL one, where the construction already
// emitted a transpose of its own: the two have to nest rather than cancel.
// Pure string generation.
auto tCodegenMatrixTranspose = test("GPU/codegenMatrixTranspose") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto normal = builder.vertexInput<Float3>();

    builder.position(float4(position, 0.0f, 1.0f));

    auto carried = builder.varying(normal);

    // Two matrices rather than one used twice, so neither construction is
    // promoted to a shared local and each call still has one under it to read.
    auto basis = float3x3(carried,
                          float3(0.0f, 1.0f, builder.constant(0.0f)),
                          float3(0.0f, builder.constant(0.0f), 1.0f));

    auto other = float3x3(float3(1.0f, builder.constant(0.0f), 0.0f),
                          carried,
                          float3(0.0f, builder.constant(0.0f), 1.0f));

    builder.fragment(float4(transpose(basis) * carried, determinant(other)));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "transpose(float3x3("));
    check(contains(metal, "determinant(float3x3("));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "transpose(transpose(float3x3("));
    check(contains(hlsl, "determinant(transpose(float3x3("));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "transpose(mat3("));
    check(contains(glsl, "determinant(mat3("));
    check(!contains(glsl, "transpose(transpose("));

    expectGlslCompiles(builder.graph());
};

// Comparisons yield a Bool, the connectives combine them, and select picks
// between two values without branching. Both backends spell all of it the same
// way, which is why none of these needs a per-backend form. Pure string
// generation.
auto tCodegenComparisons = test("GPU/codegenComparisons") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto threshold = builder.uniform<Float>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    auto inside = carried.x() < threshold && carried.y() >= 0.0f;
    auto edge = !(carried.x() == threshold);

    builder.fragment(float4(select(inside, 1.0f, 0.0f),
                            select(edge, carried.y(), threshold),
                            select(inside, carried.xy(), carried.yx())));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, " < uniforms.u0)"));
    check(contains(metal, " >= 0.0)"));
    check(contains(metal, " && "));
    check(contains(metal, "(!("));
    check(contains(metal, " == uniforms.u0)"));
    check(contains(metal, " ? 1.0 : 0.0)"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, " && "));
    check(contains(hlsl, " ? 1.0 : 0.0)"));

    expectGlslCompiles(builder.graph());
};

// A mutable local is a statement, not an expression: it is declared where it is
// created and every read after an assignment sees the assigned value. Pure
// string generation.
auto tCodegenMutableLocal = test("GPU/codegenMutableLocal") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    auto total = builder.var(0.0f);
    total += carried.x();
    total = total.get() * 2.0f;

    builder.fragment(float4(total, total, total, 1.0f));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "float v0 = 0.0;"));
    check(contains(metal, "v0 = (v0 + (input.v0).x);"));
    check(contains(metal, "v0 = (v0 * 2.0);"));
    check(contains(metal, "return float4(v0, v0, v0, 1.0);"));

    // The declaration comes before the assignments, which come before the
    // colour that reads them: statement order is recording order.
    check(metal.find("float v0 = 0.0;") < metal.find("v0 = (v0 + "));
    check(metal.find("v0 = (v0 * 2.0);") < metal.find("return float4(v0"));

    expectGlslCompiles(builder.graph());
};

// if / else, with each body scoped to its own braces. Pure string generation.
auto tCodegenBranches = test("GPU/codegenBranches") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    auto shade = builder.var(0.0f);

    builder.ifThen(
        carried.x() < 0.0f,
        [&] { shade = carried.y(); },
        [&]
        {
            auto inner = builder.var(1.0f);
            inner *= carried.y();
            shade = inner.get();
        });

    builder.fragment(float4(shade, shade, shade, 1.0f));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "if ((input.v0).x < 0.0)"));
    check(contains(metal, "\n    else\n"));

    // The else body declares a variable of its own, indented inside the block
    // that owns it.
    check(contains(metal, "\n        float v1 = 1.0;"));
    check(contains(emitHlsl(builder.graph()), "\n        float v1 = 1.0;"));

    expectGlslCompiles(builder.graph());
};

// A while loop, its two jumps, and the one rule the emitter cannot get wrong:
// the condition is printed into the header rather than bound to a local before
// it, or the loop would test a value that never changes. Pure string
// generation.
auto tCodegenLoop = test("GPU/codegenLoop") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto limit = builder.uniform<Float>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    auto travelled = builder.var(0.0f);
    auto steps = builder.var(0.0f);

    builder.loop(steps < 64.0f,
                 [&]
                 {
                     steps += 1.0f;

                     auto step = abs(carried.x()) + 0.01f;

                     builder.ifThen(step < 0.001f, [&] { builder.breakLoop(); });
                     builder.ifThen(travelled > limit,
                                    [&] { builder.continueLoop(); });

                     travelled += step;
                 });

    builder.fragment(float4(travelled, travelled, travelled, 1.0f));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "while (v1 < 64.0)"));
    check(contains(metal, "            break;"));
    check(contains(metal, "            continue;"));

    // The condition reads the variable the body writes, so it must not have
    // been hoisted: no bool local is bound ahead of the loop.
    check(metal.find("while (") < metal.find("v1 = (v1 + 1.0);"));
    check(!contains(metal, "bool t"));

    check(contains(emitHlsl(builder.graph()), "while (v1 < 64.0)"));

    expectGlslCompiles(builder.graph());
};

// A shared subtree inside a loop body is named there, not before the loop: a
// local defined outside would hold the value the first iteration computed for
// every one after it. Pure string generation.
auto tCodegenLoopLocalsStayInside = test("GPU/codegenLoopLocalsStayInside") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    auto total = builder.var(0.0f);

    builder.loop(total < 8.0f,
                 [&]
                 {
                     auto shared = sin(total.get() * carried.x());
                     total += shared * shared;
                 });

    builder.fragment(float4(total, total, total, 1.0f));

    auto metal = emitMetal(builder.graph());

    auto loopAt = metal.find("while (");
    auto localAt = metal.find("float t0 = sin(");

    check(localAt != std::string::npos);
    check(loopAt < localAt);
    check(countOccurrences(metal, "sin(") == 1);

    expectGlslCompiles(builder.graph());
};

// A value a body tests and then uses is computed once. The name spans the two
// statements, which is the shape every raymarcher has: measure the distance,
// stop if it is small enough, otherwise step by it. Pure string generation.
auto tCodegenSharedAcrossStatements = test("GPU/codegenSharedAcrossStatements") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    auto travelled = builder.var(0.0f);

    builder.loop(travelled < 10.0f,
                 [&]
                 {
                     auto distance =
                         length(float3(carried, 1.0f) * travelled.get()) - 1.0f;

                     builder.ifThen(distance < 0.001f, [&] { builder.breakLoop(); });

                     travelled += distance;
                 });

    builder.fragment(float4(travelled, travelled, travelled, 1.0f));

    auto metal = emitMetal(builder.graph());
    check(countOccurrences(metal, "length(") == 1);
    check(contains(metal, "if (t0 < 0.001)"));
    check(contains(metal, "v0 = (v0 + t0);"));

    expectGlslCompiles(builder.graph());
};

// ...and a name is given up the moment a statement writes a variable the value
// behind it was computed from, which is the one thing sharing across statements
// can get wrong. Pure string generation.
auto tCodegenStaleLocalsAreDropped = test("GPU/codegenStaleLocalsAreDropped") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    auto total = builder.var(carried.x());
    auto shade = builder.var(0.0f);

    auto scaled = sin(total.get());

    shade = scaled + scaled;
    total = total.get() + 1.0f;
    shade = scaled * 2.0f + scaled;

    builder.fragment(float4(shade, shade, shade, 1.0f));

    auto metal = emitMetal(builder.graph());

    // Two names for the one expression: what stands for sin(v0) before v0 moves
    // cannot stand for it afterwards.
    check(countOccurrences(metal, "sin(v0)") == 2);
    check(contains(metal, "float t0 = sin(v0);"));
    check(contains(metal, "float t1 = sin(v0);"));
    check(metal.find("v0 = (v0 + 1.0);") < metal.find("float t1 = sin(v0);"));

    expectGlslCompiles(builder.graph());
};

// A vector times a matrix, which is the same product read against the matrix's
// rows rather than against its columns - what a shader writes to go back
// through an orientation rather than into one. Neither backend needs a form of
// its own for it: MSL's operator and HLSL's mul() both read whichever operand
// is on the left as a row vector, so the order the two are written in is the
// whole of what tells the three products apart. That order is what this pins,
// because the other one is a different value and compiles just as happily.
auto tCodegenVectorTimesMatrix = test("GPU/codegenVectorTimesMatrix") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto angle = builder.uniform<Float>();

    builder.position(float4(position, 0.0f, 1.0f));

    auto carried = builder.varying(position);

    // Two matrices rather than one used twice, so neither construction is
    // promoted to a shared local and each product still has one under it.
    auto into =
        float2x2(float2(cos(angle), sin(angle)), float2(-sin(angle), cos(angle)));

    auto back =
        float2x2(float2(cos(angle), -sin(angle)), float2(sin(angle), cos(angle)));

    builder.fragment(float4(into * carried, carried * back));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "(float2x2("));
    check(contains(metal, " * float2x2("));

    // On HLSL the construction is transposed and the product is a call, so the
    // matrix is mul()'s first argument in one and its second in the other.
    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "mul(transpose(float2x2("));
    check(contains(hlsl, ", transpose(float2x2("));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "(mat2("));
    check(contains(glsl, " * mat2("));

    expectGlslCompiles(builder.graph());
};

// A uniform read only by the fragment expression binds the block to the
// fragment stage: the MSL fragment function gains the uniforms parameter and
// the vertex function drops it. The HLSL cbuffer is a global both stages
// already see. Pure string generation.
auto tCodegenFragmentUniformEmits = test("GPU/codegenFragmentUniformEmits") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto color = builder.uniform<Float4>();

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(color);

    auto metal = emitMetal(builder.graph());
    check(
        contains(metal, "vertex VertexOut vertexMain(VertexIn input [[stage_in]])"));
    check(contains(metal,
                   "fragment float4 fragmentMain(VertexOut input [[stage_in]],\n    "
                       + uniformDecl(RenderPass::uniformBase) + ")"));
    check(contains(metal, "return uniforms.u0;"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "cbuffer UniformsCB : register(b0)"));
    check(contains(hlsl, "return uniforms.u0;"));

    expectGlslCompiles(builder.graph());
};

// A uniform read by both stages puts the parameter on both Metal functions:
// one block, bound twice, one slot rule.
auto tCodegenSharedUniformEmits = test("GPU/codegenSharedUniformEmits") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto scale = builder.uniform<Float>();

    auto scaled = float2(position.x() * scale, position.y() * scale);
    builder.position(float4(scaled, 0.0f, 1.0f));
    builder.fragment(float4(scale, scale, scale, builder.constant(1.0f)));

    auto metal = emitMetal(builder.graph());
    check(contains(metal,
                   "vertex VertexOut vertexMain(VertexIn input [[stage_in]], "
                       + uniformDecl(RenderPass::uniformBase) + ")"));
    check(contains(metal,
                   "fragment float4 fragmentMain(VertexOut input [[stage_in]],\n    "
                       + uniformDecl(RenderPass::uniformBase) + ")"));

    expectGlslCompiles(builder.graph());
};

// GeneratedShader reports which stage reads a uniform, and it is the emitter's
// own answer rather than a second opinion: each flag is checked against whether
// the Metal signature beside it declared the block. That is what
// RenderPass::draw(program) binds from, so a bound stage and a declared
// parameter cannot drift apart. Pure string generation, no GPU device required.
auto tCodegenUniformStages = test("GPU/codegenUniformStages") = []
{
    // build() emits the host's backend, so the signature is read through
    // emitMetal for a platform-independent comparison; the flags come off the
    // graph and are the same either way.
    auto stagesOf = [](const ShaderGraph& graph, const GeneratedShader& generated)
    {
        auto metal = emitMetal(graph);
        auto declaration = uniformDecl(RenderPass::uniformBase);

        auto vertexDeclares = contains(
            metal, "vertexMain(VertexIn input [[stage_in]], " + declaration);
        auto fragmentDeclares = contains(
            metal, "fragmentMain(VertexOut input [[stage_in]],\n    " + declaration);

        // The flag and the signature are two statements of one fact; assert
        // they agree before reading either.
        check(generated.vertexReadsUniforms() == vertexDeclares);
        check(generated.fragmentReadsUniforms() == fragmentDeclares);
    };

    // Read only by the position: the fragment stage is never bound.
    auto vertexOnly = ShaderBuilder {};
    auto vertexPosition = vertexOnly.vertexInput<Float2>();
    auto scale = vertexOnly.uniform<Float>();
    vertexOnly.position(
        float4(vertexPosition.x() * scale, vertexPosition.y() * scale, 0.0f, 1.0f));
    vertexOnly.fragment(float4(vertexOnly.constant(1.0f),
                               vertexOnly.constant(1.0f),
                               vertexOnly.constant(1.0f),
                               vertexOnly.constant(1.0f)));

    auto vertexShader = vertexOnly.build();
    stagesOf(vertexOnly.graph(), vertexShader);
    check(vertexShader.vertexReadsUniforms());
    check(!vertexShader.fragmentReadsUniforms());

    // Read only by the colour: the vertex stage is never bound.
    auto fragmentOnly = ShaderBuilder {};
    auto fragmentPosition = fragmentOnly.vertexInput<Float2>();
    auto color = fragmentOnly.uniform<Float4>();
    fragmentOnly.position(float4(fragmentPosition, 0.0f, 1.0f));
    fragmentOnly.fragment(color);

    auto fragmentShader = fragmentOnly.build();
    stagesOf(fragmentOnly.graph(), fragmentShader);
    check(!fragmentShader.vertexReadsUniforms());
    check(fragmentShader.fragmentReadsUniforms());

    // Declared and read by neither stage: nothing is bound at all, though the
    // program still has a block to pack.
    auto unread = ShaderBuilder {};
    auto unreadPosition = unread.vertexInput<Float2>();
    auto unusedTint = unread.uniform<Float4>();
    (void) unusedTint;
    unread.position(float4(unreadPosition, 0.0f, 1.0f));
    unread.fragment(float4(unread.constant(1.0f),
                           unread.constant(0.0f),
                           unread.constant(0.0f),
                           unread.constant(1.0f)));

    auto unreadShader = unread.build();
    stagesOf(unread.graph(), unreadShader);
    check(!unreadShader.vertexReadsUniforms());
    check(!unreadShader.fragmentReadsUniforms());

    expectGlslCompiles(vertexOnly.graph());
    expectGlslCompiles(fragmentOnly.graph());
    expectGlslCompiles(unread.graph());
};

// A uniform read only from inside a statement still counts towards the fragment
// stage: the flag is collected over the statement roots, not over the colour
// expression alone. Without that a shader whose uniform is read only inside a
// loop or a branch would go unbound and read garbage - the same trap the
// declaration walk already guards against.
auto tCodegenUniformInStatementBinds =
    test("GPU/codegenUniformInStatementBinds") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto carried = builder.varying(position);
    auto threshold = builder.uniform<Float>();

    builder.position(float4(position, 0.0f, 1.0f));

    auto shade = builder.var(0.0f);
    builder.ifThen(carried.x() > threshold, [&] { shade = threshold; });

    builder.fragment(float4(shade, shade, shade, 1.0f));

    auto generated = builder.build();
    check(!generated.vertexReadsUniforms());
    check(generated.fragmentReadsUniforms());
    check(contains(emitMetal(builder.graph()),
                   "fragmentMain(VertexOut input [[stage_in]],\n    "
                       + uniformDecl(RenderPass::uniformBase)));

    expectGlslCompiles(builder.graph());
};

// A texture() declaration reaches both backends with paired texture / sampler
// bindings at the same index: fragment function parameters on Metal, globals
// with t/s registers on D3D. Pure string generation.
auto tCodegenTextureEmits = test("GPU/codegenTextureEmits") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto uv = builder.vertexInput<Float2>();
    auto image = builder.texture();
    auto varyingUv = builder.varying(uv);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(sample(image, varyingUv));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "texture2d<float> texture0 [[texture(0)]]"));
    check(contains(metal, "sampler sampler0 [[sampler(0)]]"));
    check(contains(metal, "texture0.sample(sampler0, input.v0)"));

    // The sampler is named for the sampling configuration, not for the
    // texture, and that is the whole of the difference between the two
    // backends' declarations: MSL passes a sampler per texture as a function
    // argument, HLSL binds one per configuration to a register. Default
    // sampling is Nearest/Clamp, which is configuration 0.
    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "Texture2D texture0 : register(t0);"));
    check(contains(hlsl, "SamplerState samplerConfig0 : register(s0);"));
    check(contains(hlsl, "texture0.Sample(samplerConfig0, input.v0)"));

    // The vertex stage carries no texture parameters; only the fragment
    // signature gains them on Metal.
    check(
        contains(metal, "vertex VertexOut vertexMain(VertexIn input [[stage_in]])"));

    // GLSL's combined image sampler makes the sample name only the texture.
    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl,
                   Strings::format("layout(set = 0, binding = {}) uniform "
                                   "sampler2D texture0;",
                                   vulkanTextureBinding(0))));
    check(contains(glsl, "texture(texture0, vary0)"));
    check(!contains(glsl, "sampler0"));
    check(!contains(glsl, "samplerConfig"));

    expectGlslCompiles(builder.graph());
};

// A cubeTexture() declaration changes the declared type and nothing else. The
// sampler sits at the same register, the slot comes from the same counter - a
// cube declared beside a 2D image lands on slot 1 - and the sample is spelled
// exactly as the 2D one is, because both shading languages read both kinds
// through the same call and let the coordinate's width choose.
//
// That last part is the reason this is a test rather than a comment: it means
// ExprKind::Sample never asks what shape the texture is, so the only thing
// standing between a cube and a Texture2D in the generated source is these four
// declaration sites. Pure string generation.
auto tCodegenCubeTextureEmits = test("GPU/codegenCubeTextureEmits") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto uv = builder.vertexInput<Float2>();
    auto normal = builder.vertexInput<Float3>();
    auto flat = builder.texture();
    auto cube = builder.cubeTexture();
    auto varyingUv = builder.varying(uv);
    auto varyingNormal = builder.varying(normal);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(sample(flat, varyingUv) * sample(cube, varyingNormal));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "texture2d<float> texture0 [[texture(0)]]"));
    check(contains(metal, "texturecube<float> texture1 [[texture(1)]]"));
    check(contains(metal, "sampler sampler1 [[sampler(1)]]"));
    check(contains(metal, "texture1.sample(sampler1, input.v1)"));

    // Both textures were declared with the same (default) sampling, so on
    // HLSL there is exactly one SamplerState between them and both samples go
    // through it. This is what keeps a texture slot from costing a sampler
    // register - there are 16 of those and rather more slots than that.
    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "Texture2D texture0 : register(t0);"));
    check(contains(hlsl, "TextureCube texture1 : register(t1);"));
    check(contains(hlsl, "SamplerState samplerConfig0 : register(s0);"));
    check(!contains(hlsl, "samplerConfig1"));
    check(contains(hlsl, "texture1.Sample(samplerConfig0, input.v1)"));

    // Not a Texture2DArray and not a texture2d_array: the cube's own type is the
    // one thing that has to be right, and both backends have a near neighbour
    // that would compile and sample nothing.
    check(!contains(hlsl, "Texture2DArray"));
    check(!contains(metal, "texture2d_array"));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl,
                   Strings::format("layout(set = 0, binding = {}) uniform "
                                   "sampler2D texture0;",
                                   vulkanTextureBinding(0))));
    check(contains(glsl,
                   Strings::format("layout(set = 0, binding = {}) uniform "
                                   "samplerCube texture1;",
                                   vulkanTextureBinding(1))));
    check(contains(glsl, "texture(texture1, vary1)"));
    check(!contains(glsl, "sampler2DArray"));

    expectGlslCompiles(builder.graph());
};

// Choosing the mip level is where the two backends stop agreeing on the call:
// Metal passes it to the same sample(), HLSL has a method of its own for it.
// One graph node, so a shader says it once. Pure string generation.
auto tCodegenSampleLevelEmits = test("GPU/codegenSampleLevelEmits") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto uv = builder.vertexInput<Float2>();
    auto image = builder.texture();
    auto varyingUv = builder.varying(uv);
    auto level = builder.uniform<Float>();

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(sample(image, varyingUv, level));

    auto metal = emitMetal(builder.graph());
    check(
        contains(metal, "texture0.sample(sampler0, input.v0, level(uniforms.u0))"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl,
                   "texture0.SampleLevel(samplerConfig0, input.v0, uniforms.u0)"));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "textureLod(texture0, vary0, uniforms.u0)"));
    check(!contains(glsl, "texture(texture0"));

    expectGlslCompiles(builder.graph());
};

// A level given as a plain float needs no anchoring by the caller: the texture
// already carries the graph the constant records into. Reading the top of the
// pyramid is what most shaders that pick a level at all are asking for, so it
// would otherwise be the one call that needs a ShaderBuilder in scope.
auto tCodegenLiteralSampleLevel = test("GPU/codegenLiteralSampleLevel") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto uv = builder.vertexInput<Float2>();
    auto image = builder.texture();
    auto varyingUv = builder.varying(uv);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(sample(image, varyingUv, 0.0f));

    check(contains(emitMetal(builder.graph()),
                   "texture0.sample(sampler0, input.v0, level(0.0))"));

    check(contains(emitHlsl(builder.graph()),
                   "texture0.SampleLevel(samplerConfig0, input.v0, 0.0)"));

    expectGlslCompiles(builder.graph());
};

// A texel read takes no sampler at all, and the coordinate goes through int2 on
// both backends: Metal reads unsigned, so a negative coordinate has to become a
// large one there rather than an undefined conversion, which is what makes it
// read as zero on both. Pure string generation.
auto tCodegenFetchEmits = test("GPU/codegenFetchEmits") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto uv = builder.vertexInput<Float2>();
    auto image = builder.texture();
    auto varyingUv = builder.varying(uv);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(fetch(image, varyingUv));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "texture0.read(uint2(int2(input.v0)))"));
    check(!contains(metal, "texture0.sample"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "texture0.Load(int3(int2(input.v0), 0))"));
    check(!contains(hlsl, "texture0.Sample"));

    // texelFetch has no derivatives, so GLSL takes the level as an argument.
    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "texelFetch(texture0, ivec2(vary0), 0)"));
    check(!contains(glsl, "texture(texture0"));

    expectGlslCompiles(builder.graph());
};

// A compute kernel authored via the EDSL: storage buffers, the thread id, a
// uniform and a store. The kernel scaffolding differs per backend (function
// parameters on Metal, globals + numthreads on D3D); the body and the implicit
// element-count guard are shared. Pure string generation.
auto tCodegenComputeEmits = test("GPU/codegenComputeEmits") = []
{
    auto builder = ShaderBuilder {};

    auto input = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto scale = builder.uniform<Float>();
    auto gid = builder.threadId();

    builder.write(output, gid, input[gid] * scale);

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "kernel void computeMain("));
    check(contains(metal, "device const float* buffer0 [[buffer(0)]]"));
    check(contains(metal, "device float* buffer1 [[buffer(1)]]"));
    check(contains(metal, uniformDecl(ComputePass::uniformBase)));
    check(contains(metal, "uint gid [[thread_position_in_grid]]"));
    check(contains(metal, "uint count;"));
    check(contains(metal, "if (gid >= uniforms.count)"));
    check(contains(metal, "buffer1[gid] = (buffer0[gid] * uniforms.u0);"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "StructuredBuffer<float> buffer0 : register(t0);"));
    check(contains(hlsl, "RWStructuredBuffer<float> buffer1 : register(u1);"));
    check(contains(hlsl, "cbuffer UniformsCB : register(b0)"));
    check(contains(hlsl, "[numthreads(64, 1, 1)]"));
    check(contains(hlsl, "uint3 threadId : SV_DispatchThreadID"));
    check(contains(hlsl, "uint gid = threadId.x;"));
    check(contains(hlsl, "if (gid >= uniforms.count)"));
    check(contains(hlsl, "buffer1[gid] = (buffer0[gid] * uniforms.u0);"));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl,
                   Strings::concat("layout(std430, set = 0, binding = ",
                                   vulkanComputeBufferBinding(0),
                                   ") readonly buffer Buffer0\n{\n    float "
                                   "buffer0[];\n};")));
    check(
        contains(glsl,
                 Strings::concat("layout(std430, set = 0, binding = ",
                                 vulkanComputeBufferBinding(1),
                                 ") buffer Buffer1\n{\n    float buffer1[];\n};")));
    check(contains(glsl, "uint count;"));
    check(contains(glsl, "    uint gid = gl_GlobalInvocationID.x;"));
    check(contains(glsl, "if (gid >= uniforms.count)"));
    check(contains(glsl, "buffer1[gid] = (buffer0[gid] * uniforms.u0);"));

    expectGlslCompiles(builder.graph());
};

// A buffer element read more than once hoists into a named local like any
// other shared operation, and build() marks the source as compute with the
// kernel entry point and no vertex layout. A kernel without user uniforms
// still gets the block: the implicit count lives there.
auto tCodegenComputeSharedRead = test("GPU/codegenComputeSharedRead") = []
{
    auto builder = ShaderBuilder {};

    auto input = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto gid = builder.threadId();

    auto value = input[gid];
    builder.write(output, gid, value * value);

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "struct Uniforms"));
    check(contains(metal, "uint count;"));
    check(contains(metal, "    float t0 = buffer0[gid];\n"));
    check(contains(metal, "buffer1[gid] = (t0 * t0);"));
    check(countOccurrences(metal, "buffer0[gid]") == 1);

    auto shader = builder.build();
    check(shader.source.isCompute());
    check(shader.source.computeEntry == "computeMain");
    check(shader.vertexLayout.attributes.size() == 0);

    expectGlslCompiles(builder.graph());
};

// Index arithmetic: uint operators against uint values and integer literals
// (recorded as uint constant nodes), a uint uniform read inside an index
// expression, and uint min/max. The spelling is shared by both backends.
auto tCodegenComputeIndexArithmetic = test("GPU/codegenComputeIndexArithmetic") = []
{
    auto builder = ShaderBuilder {};

    auto input = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto length = builder.uniform<UInt>();
    auto gid = builder.threadId();

    auto previous = input[(gid + length - 1u) % length];
    auto next = input[min(gid + 1u, max(length, 1u) - 1u)];
    builder.write(output, gid * 2u, (previous + next) / 2.0f);

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "uint u0;"));
    check(contains(metal, "buffer0[(((gid + uniforms.u0) - 1u) % uniforms.u0)]"));
    check(contains(metal, "min((gid + 1u), (max(uniforms.u0, 1u) - 1u))"));
    check(contains(metal, "buffer1[(gid * 2u)] = "));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "uint u0;"));
    check(contains(hlsl, "buffer0[(((gid + uniforms.u0) - 1u) % uniforms.u0)]"));
    check(contains(hlsl, "buffer1[(gid * 2u)] = "));

    expectGlslCompiles(builder.graph());
};

// The uint comparisons, and the loop they unlock: a reduction kernel is a
// Var<UInt> counter tested against a uint bound - until these existed the
// counter had to be a float carried in lockstep beside the index. The literal
// forms record uint constant nodes, so the whole header spells in uints. Pure
// string generation.
auto tCodegenComputeUIntLoop = test("GPU/codegenComputeUIntLoop") = []
{
    auto builder = ShaderBuilder {};

    auto input = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto count = builder.uniform<UInt>();
    auto gid = builder.threadId();

    auto total = builder.var(0.0f);
    auto i = builder.var(0u);

    builder.loop(i < count,
                 [&]
                 {
                     total += input[gid * count + i];
                     i += 1u;
                 });

    builder.ifThen(gid == 0u, [&] { total *= 2.0f; });

    builder.write(output, gid, total);

    for (const auto& dialect: everyDialect(builder.graph()))
    {
        const auto& source = dialect.source;

        check(contains(source, "uint v1 = 0u;"));
        check(contains(source, "while (v1 < uniforms.u0)"));
        check(contains(source, "v1 = (v1 + 1u);"));
        check(contains(source, "if (gid == 0u)"));

        // The condition reads the counter the body advances, so it must be
        // printed into the header rather than bound to a local before it.
        check(source.find("while (") < source.find("v1 = (v1 + 1u);"));
    }

    expectGlslCompiles(builder.graph());
};

// Crossing between the index vocabularies: into the signed one for arithmetic
// that may go below zero, back out with toUInt once clamped, and toUInt of a
// float scalar truncating towards zero. Constructor-style casts, spelled the
// same by both backends. Pure string generation.
auto tCodegenComputeIndexCasts = test("GPU/codegenComputeIndexCasts") = []
{
    auto builder = ShaderBuilder {};

    auto input = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto scale = builder.uniform<Float>();
    auto gid = builder.threadId();

    auto previous = input[toUInt(max(toInt(gid) - 1, 0))];
    auto scaled = input[toUInt(toFloat(gid) * scale)];

    builder.write(output, gid, previous + scaled);

    for (const auto& dialect: everyDialect(builder.graph()))
    {
        check(contains(dialect.source, "uint(max((int(gid) - 1), 0))"));
        check(contains(dialect.source, "uint((float(gid) * uniforms.u0))"));
    }

    expectGlslCompiles(builder.graph());
};

// A 2D kernel: threadPosition() gives a pair of indices, which changes the
// entry signature, the threadgroup shape and the implicit extents the guard
// reads. Asserting the emitted signature rather than only the runtime result is
// the point - a rank that reached the dispatch but not the emitter would leave
// the kernel reading a thread id of the wrong shape and say nothing about it.
auto tCodegenCompute2D = test("GPU/codegenCompute2D") = []
{
    auto builder = ShaderBuilder {};

    auto output = builder.outputBuffer();
    auto position = builder.threadPosition();

    builder.write(output, position.y * 16u + position.x, toFloat(position.x));

    auto shader = builder.build();
    check(shader.dispatchRank() == DispatchRank::TwoD);

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "uint2 gid [[thread_position_in_grid]]"));
    check(contains(metal, "uint width;"));
    check(contains(metal, "uint height;"));
    check(!contains(metal, "uint count;"));
    check(
        contains(metal, "if (gid.x >= uniforms.width || gid.y >= uniforms.height)"));
    check(contains(metal, "buffer0[((gid.y * 16u) + gid.x)] = float(gid.x);"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "[numthreads(8, 8, 1)]"));
    check(contains(hlsl, "uint3 threadId : SV_DispatchThreadID"));
    check(contains(hlsl, "uint2 gid = threadId.xy;"));
    check(
        contains(hlsl, "if (gid.x >= uniforms.width || gid.y >= uniforms.height)"));
    check(contains(hlsl, "buffer0[((gid.y * 16u) + gid.x)] = float(gid.x);"));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl,
                   Strings::format("layout(local_size_x = {0}, local_size_y = {0}, "
                                   "local_size_z = 1) in;",
                                   ComputePass::threadGroupSize2D)));
    check(contains(glsl, "    uvec2 gid = gl_GlobalInvocationID.xy;"));
    check(
        contains(glsl, "if (gid.x >= uniforms.width || gid.y >= uniforms.height)"));
    check(contains(glsl, "buffer0[((gid.y * 16u) + gid.x)] = float(gid.x);"));

    expectGlslCompiles(builder.graph());
};

// A kernel may name the group it is dispatched in, and the entry point is
// emitted for that group rather than for the stock one. MSL declares no group
// at all - there the number reaches the pipeline through the dispatch - so the
// shape rides on the generated ShaderSource for every backend alike.
auto tCodegenThreadGroupShape = test("GPU/codegenThreadGroupShape") = []
{
    auto wide = ShaderBuilder {};
    wide.setThreadGroupShape({256});

    auto wideOutput = wide.outputBuffer();
    auto gid = wide.threadId();
    wide.write(wideOutput, gid, toFloat(gid));

    check(contains(emitHlsl(wide.graph()), "[numthreads(256, 1, 1)]"));
    check(contains(
        emitGlsl(wide.graph()),
        "layout(local_size_x = 256, local_size_y = 1, local_size_z = 1) in;"));
    check(!contains(emitMetal(wide.graph()), "numthreads"));
    check(wide.build().source.threadGroup.x == 256);

    auto tiled = ShaderBuilder {};
    tiled.setThreadGroupShape({16, 16});

    auto tiledOutput = tiled.outputBuffer();
    auto p = tiled.threadPosition();
    tiled.write(tiledOutput, p.y * 64u + p.x, toFloat(p.x));

    check(contains(emitHlsl(tiled.graph()), "[numthreads(16, 16, 1)]"));
    check(contains(
        emitGlsl(tiled.graph()),
        "layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;"));
    check(tiled.build().source.threadGroup.y == 16);

    // And a kernel that named nothing still gets the stock shape for its rank.
    auto stock = ShaderBuilder {};

    auto stockOutput = stock.outputBuffer();
    auto q = stock.threadPosition();
    stock.write(stockOutput, q.y * 64u + q.x, toFloat(q.x));

    check(contains(emitHlsl(stock.graph()), "[numthreads(8, 8, 1)]"));
    check(contains(
        emitGlsl(stock.graph()),
        "layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;"));

    expectGlslCompiles(wide.graph());
    expectGlslCompiles(tiled.graph());
    expectGlslCompiles(stock.graph());
};

// A kernel that reads one texture and writes another. Read and written
// textures take slots from one counter, because Metal binds both to one texture
// index space; on D3D they land in the t and u spaces they share with the
// storage buffers, above every buffer slot. Pure string generation.
auto tCodegenComputeTextureWrite = test("GPU/codegenComputeTextureWrite") = []
{
    auto builder = ShaderBuilder {};

    auto source = builder.texture();
    auto target = builder.writableTexture();
    auto p = builder.threadPosition();

    builder.write(
        target, p.x, p.y, sample(source, float2(toFloat(p.x), toFloat(p.y))));

    auto shader = builder.build();
    check(shader.source.isCompute());
    check(shader.source.computeEntry == "computeMain");

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "texture2d<float> texture0 [[texture(0)]]"));
    check(contains(metal, "sampler sampler0 [[sampler(0)]]"));
    check(
        contains(metal, "texture2d<float, access::write> texture1 [[texture(1)]]"));

    // A written texture has no sampler on either backend: there is nothing to
    // sample it with and nothing to read out of it.
    check(!contains(metal, "sampler sampler1"));
    check(contains(metal,
                   "texture1.write(texture0.sample(sampler0, float2(float(gid.x), "
                   "float(gid.y))), uint2(gid.x, gid.y));"));

    // Written from ComputePass::textureRegisterBase rather than from a literal,
    // since the base is where the buffer slots end - move the one and the other
    // moves with it, and a test naming a number would only say where it used to
    // be.
    auto textureRegister = [](int slot)
    { return Strings::toString(ComputePass::textureRegisterBase + slot); };

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl,
                   "Texture2D texture0 : register(t" + textureRegister(0) + ");"));
    check(contains(hlsl, "SamplerState samplerConfig0 : register(s0);"));
    check(contains(hlsl,
                   "RWTexture2D<float4> texture1 : register(u" + textureRegister(1)
                       + ");"));
    check(contains(hlsl,
                   "texture1[uint2(gid.x, gid.y)] = texture0.Sample(samplerConfig0, "
                   "float2(float(gid.x), float(gid.y)));"));

    // A GLSL image store takes a *signed* coordinate, and writeonly is what
    // keeps the declaration agnostic of the texture's format.
    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl,
                   Strings::format("layout(set = 0, binding = {}) uniform "
                                   "sampler2D texture0;",
                                   vulkanComputeTextureBinding(0))));
    check(contains(glsl,
                   Strings::format("layout(set = 0, binding = {}) uniform "
                                   "writeonly image2D texture1;",
                                   vulkanComputeTextureBinding(1))));
    check(contains(glsl,
                   "imageStore(texture1, ivec2(gid.x, gid.y), texture(texture0, "
                   "vec2(float(gid.x), float(gid.y))));"));
    check(!contains(glsl, "uint2(gid.x, gid.y)"));

    expectGlslCompiles(builder.graph());
};

// Two textures sampled two different ways get two SamplerStates, at the
// registers their configurations name - and a third texture sampled like the
// first gets no sampler of its own.
//
// This is the other half of codegenCubeTextureEmits, which checks that sharing
// happens; this checks that it is sharing rather than collapsing. Between them
// they pin the rule: one sampler per *configuration used*, never per texture
// and never one for the whole shader.
auto tCodegenSamplerPerConfiguration =
    test("GPU/codegenSamplerPerConfiguration") = []
{
    auto builder = ShaderBuilder {};

    const auto nearestClamp = TextureSampling {};
    const auto linearRepeat =
        TextureSampling {TextureFilter::Linear, TextureAddressMode::Repeat};

    auto position = builder.vertexInput<Float2>();
    auto uv = builder.vertexInput<Float2>();
    auto crisp = builder.texture(nearestClamp);
    auto smooth = builder.texture(linearRepeat);
    auto alsoCrisp = builder.texture(nearestClamp);
    auto varyingUv = builder.varying(uv);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(sample(crisp, varyingUv) * sample(smooth, varyingUv)
                     * sample(alsoCrisp, varyingUv));

    auto hlsl = emitHlsl(builder.graph());

    const auto crispIndex = Strings::toString(samplingIndex(nearestClamp));
    const auto smoothIndex = Strings::toString(samplingIndex(linearRepeat));

    check(crispIndex != smoothIndex);

    check(contains(hlsl,
                   "SamplerState samplerConfig" + crispIndex + " : register(s"
                       + crispIndex + ");"));
    check(contains(hlsl,
                   "SamplerState samplerConfig" + smoothIndex + " : register(s"
                       + smoothIndex + ");"));

    check(contains(hlsl, "texture0.Sample(samplerConfig" + crispIndex + ","));
    check(contains(hlsl, "texture1.Sample(samplerConfig" + smoothIndex + ","));
    check(contains(hlsl, "texture2.Sample(samplerConfig" + crispIndex + ","));

    // Metal is unchanged by any of this: a sampler per texture, in the
    // signature, because MSL has no registers to share.
    auto metal = emitMetal(builder.graph());
    check(contains(metal, "sampler sampler0 [[sampler(0)]]"));
    check(contains(metal, "sampler sampler1 [[sampler(1)]]"));
    check(contains(metal, "sampler sampler2 [[sampler(2)]]"));

    expectGlslCompiles(builder.graph());
};

// A kernel whose only output is a texture is still a kernel: recording any
// store is what marks the graph as one, and a graph with no storage buffer at
// all emits none.
auto tCodegenComputeTextureOnly = test("GPU/codegenComputeTextureOnly") = []
{
    auto builder = ShaderBuilder {};

    auto target = builder.writableTexture();
    auto p = builder.threadPosition();
    auto shade = toFloat(p.x) * 0.25f;

    builder.write(target, p.x, p.y, float4(shade, shade, shade, 1.0f));

    auto shader = builder.build();
    check(shader.source.isCompute());

    for (const auto& dialect: everyDialect(builder.graph()))
    {
        check(!contains(dialect.source, "buffer0"));
        check(contains(dialect.source, "uniforms.width"));
        check(contains(dialect.source, "float t0 = (float(gid.x) * 0.25);"));
    }

    expectGlslCompiles(builder.graph());
};

// The 1D kernel keeps its scalar signature and its single count: the rank is a
// property of what the body asked for, not a new default.
auto tCodegenCompute1DUnchanged = test("GPU/codegenCompute1DKeepsScalarId") = []
{
    auto builder = ShaderBuilder {};

    auto output = builder.outputBuffer();
    auto gid = builder.threadId();

    builder.write(output, gid, toFloat(gid));

    auto shader = builder.build();
    check(shader.dispatchRank() == DispatchRank::OneD);

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "uint gid [[thread_position_in_grid]]"));
    check(!contains(metal, "uint2 gid"));
    check(contains(metal, "if (gid >= uniforms.count)"));

    expectGlslCompiles(builder.graph());
};

// Vector reads and writes over a buffer of records: read4(i) is elements
// 4i..4i+3 and write(out, i, Float4) puts four back at the same place, so a
// kernel over a struct of four floats never spells the stride. The buffer is
// still a run of floats underneath, which is what keeps its bytes bindable as a
// per-instance stream - but the read of one is a single sixteen-byte load where
// the dialect has a spelling for one.
auto tCodegenComputeVectorElements = test("GPU/codegenComputeVectorElements") = []
{
    auto builder = ShaderBuilder {};

    auto input = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto i = builder.threadId();

    auto record = input.read4(i);
    builder.write(output, i, record * 2.0f);

    for (const auto& dialect: everyDialect(builder.graph()))
    {
        const auto& text = dialect.source;

        // The base index is computed once for the whole kernel. The read and
        // the write build it through separate calls, but the product is the
        // same pure expression, so the graph hands both the one node.
        check(contains(text, "uint t0 = (gid * 4u);"));
        check(countOccurrences(text, "(gid * 4u)") == 1);

        // One store per component, at the record's own offsets.
        check(contains(text, "buffer1[t0] = (t1).x;"));
        check(contains(text, "buffer1[(t0 + 1u)] = (t1).y;"));
        check(contains(text, "buffer1[(t0 + 2u)] = (t1).z;"));
        check(contains(text, "buffer1[(t0 + 3u)] = (t1).w;"));
    }

    // Metal reads the four floats as one packed vector through the pointer it
    // was handed - a packed one, because a BufferRange may start at any
    // four-byte offset and a float4 load may not.
    auto metal = emitMetal(builder.graph());

    check(contains(
        metal,
        "float4 t1 = (float4(*((device const packed_float4*) (buffer0 + t0))) "
        "* 2.0);"));
    check(!contains(metal, "buffer0[t0]"));

    // The other two have nothing to reinterpret: a StructuredBuffer<float> and
    // an std430 block of floats are runs of scalars and are read as such.
    for (const auto& dialect: {Dialect {emitHlsl(builder.graph()), false},
                               Dialect {emitGlsl(builder.graph()), true}})
    {
        auto vec4 = std::string(dialect.spell(ValueType::Float4));

        check(contains(dialect.source,
                       vec4 + " t1 = (" + vec4
                           + "(buffer0[t0], buffer0[t0 + 1u], buffer0[t0 + 2u], "
                             "buffer0[t0 + 3u]) * 2.0);"));
        check(!contains(dialect.source, "packed_float4"));
    }

    expectGlslCompiles(builder.graph());
};

// The narrower widths address their own records: read2 strides by two and
// read3 by three, so a buffer of pairs and one of triples each index in their
// own units.
auto tCodegenComputeVectorStrides = test("GPU/codegenComputeVectorStrides") = []
{
    auto builder = ShaderBuilder {};

    auto input = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto i = builder.threadId();

    builder.write(output, i, input.read2(i));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "uint t0 = (gid * 2u);"));
    check(contains(
        metal,
        "float2 t1 = float2(*((device const packed_float2*) (buffer0 + t0)));"));
    check(contains(metal, "buffer1[(t0 + 1u)] = (t1).y;"));
    check(!contains(metal, "t0 + 2u"));

    auto triples = ShaderBuilder {};
    auto source = triples.inputBuffer();
    auto index = triples.threadId();
    triples.write(triples.outputBuffer(), index, source.read3(index));

    auto hlsl = emitHlsl(triples.graph());
    check(contains(hlsl, "uint t0 = (gid * 3u);"));
    check(contains(
        hlsl,
        "float3 t1 = float3(buffer0[t0], buffer0[t0 + 1u], buffer0[t0 + 2u]);"));
    check(contains(hlsl, "buffer1[(t0 + 2u)] = (t1).z;"));
    check(!contains(hlsl, "t0 + 3u"));

    // And the three-wide Metal form is the twelve-byte packed one, not a
    // float4 load that would read a float past the record.
    check(contains(emitMetal(triples.graph()), "packed_float3"));
    check(!contains(emitMetal(triples.graph()), "packed_float4"));

    expectGlslCompiles(builder.graph());
    expectGlslCompiles(triples.graph());
};

// The wide store: the same bytes the record write lays down, as one store where
// the dialect has a spelling for one. Metal reinterprets the address it is
// writing to - a packed vector pointer, so four-byte alignment and not sixteen,
// exactly as the read's is - and the other two print the subscripts it stands
// in for.
auto tCodegenWideStore = test("GPU/codegenWideStore") = []
{
    auto builder = ShaderBuilder {};

    auto input = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto i = builder.threadId();

    builder.write4(output, i, input.read4(i) * 2.0f);

    // The read and the store build the same base through separate calls, so it
    // is one node and one name on every dialect.
    for (const auto& dialect: everyDialect(builder.graph()))
    {
        check(contains(dialect.source, "uint t0 = (gid * 4u);"));
        check(countOccurrences(dialect.source, "(gid * 4u)") == 1);
    }

    auto metal = emitMetal(builder.graph());

    check(contains(metal, "*((device packed_float4*) (buffer1 + t0)) = t1;"));
    check(!contains(metal, "buffer1["));

    for (const auto& dialect: {Dialect {emitHlsl(builder.graph()), false},
                               Dialect {emitGlsl(builder.graph()), true}})
    {
        check(contains(dialect.source, "buffer1[t0] = (t1).x;"));
        check(contains(dialect.source, "buffer1[t0 + 1u] = (t1).y;"));
        check(contains(dialect.source, "buffer1[t0 + 2u] = (t1).z;"));
        check(contains(dialect.source, "buffer1[t0 + 3u] = (t1).w;"));
        check(!contains(dialect.source, "packed_float4"));
    }

    expectGlslCompiles(builder.graph());
};

// The narrow wide stores address their own records, and the value is named
// before any component of it reaches memory - which is what makes a store over
// the buffer it just read mean what it says where the expansion would otherwise
// read back an element it had already overwritten.
auto tCodegenWideStoreStrides = test("GPU/codegenWideStoreStrides") = []
{
    auto pairs = ShaderBuilder {};
    auto pairOutput = pairs.outputBuffer();
    auto pairIndex = pairs.threadId();

    pairs.write2(pairOutput, pairIndex, pairOutput.read2(pairIndex).yx());

    auto metal = emitMetal(pairs.graph());

    check(contains(metal,
                   "float2 t1 = (float2(buffer0[t0], buffer0[(t0 + 1u)])).yx;"));
    check(contains(metal, "*((device packed_float2*) (buffer0 + t0)) = t1;"));
    check(!contains(metal, "packed_float4"));

    auto hlsl = emitHlsl(pairs.graph());

    check(
        contains(hlsl, "float2 t1 = (float2(buffer0[t0], buffer0[(t0 + 1u)])).yx;"));
    check(contains(hlsl, "buffer0[t0] = (t1).x;"));
    check(contains(hlsl, "buffer0[t0 + 1u] = (t1).y;"));
    check(!contains(hlsl, "t0 + 2u"));

    auto triples = ShaderBuilder {};
    auto source = triples.inputBuffer();
    auto index = triples.threadId();

    triples.write3(triples.outputBuffer(), index, source.read3(index));

    check(contains(emitMetal(triples.graph()),
                   "*((device packed_float3*) (buffer1 + t0)) = t1;"));
    check(contains(emitHlsl(triples.graph()), "buffer1[t0 + 2u] = (t1).z;"));
    check(!contains(emitHlsl(triples.graph()), "t0 + 3u"));

    expectGlslCompiles(pairs.graph());
    expectGlslCompiles(triples.graph());
};

// An index computed from the very buffer being written. Metal prints the
// address once and could inline it; HLSL and GLSL print it into all four
// subscripts, so inlined it would be re-evaluated after the first component had
// already landed on it - reading back a value this store had just written and
// addressing the rest of the record somewhere else entirely. Naming it is what
// keeps the three dialects saying one thing.
auto tCodegenWideStoreHoldsItsIndex = test("GPU/codegenWideStoreHoldsItsIndex") = []
{
    auto builder = ShaderBuilder {};

    auto output = builder.outputBuffer();
    auto i = builder.threadId();
    auto where = toUInt(output[i]);

    builder.write4(output, where, float4(builder.constant(1.0f), 2.0f, 3.0f, 4.0f));

    // The element the address is computed from is read once on every dialect,
    // which is the whole of the claim.
    for (const auto& dialect: everyDialect(builder.graph()))
        check(countOccurrences(dialect.source, "buffer0[gid]") == 1);

    for (const auto& dialect: {Dialect {emitHlsl(builder.graph()), false},
                               Dialect {emitGlsl(builder.graph()), true}})
    {
        check(contains(dialect.source, "uint t0 = (uint(buffer0[gid]) * 4u);"));
        check(contains(dialect.source, "buffer0[t0] = (t1).x;"));
        check(contains(dialect.source, "buffer0[t0 + 1u] = (t1).y;"));
        check(contains(dialect.source, "buffer0[t0 + 2u] = (t1).z;"));
        check(contains(dialect.source, "buffer0[t0 + 3u] = (t1).w;"));
    }

    expectGlslCompiles(builder.graph());
};

// A pure base is named on the expanding backends too, where leaving it inline
// would evaluate it once per component - the scalar store prints it once, and
// the wide one should not cost more than the store it replaces.
auto tCodegenWideStoreNamesItsBase = test("GPU/codegenWideStoreNamesItsBase") = []
{
    auto builder = ShaderBuilder {};

    auto output = builder.outputBuffer();
    auto scale = builder.uniform<Float>();
    auto i = builder.threadId();

    builder.write4(output, i, float4(scale, scale, scale, scale));

    for (const auto& dialect: {Dialect {emitHlsl(builder.graph()), false},
                               Dialect {emitGlsl(builder.graph()), true}})
    {
        check(contains(dialect.source, "uint t0 = (gid * 4u);"));
        check(countOccurrences(dialect.source, "(gid * 4u)") == 1);
    }

    // Metal prints the address once anyway, so it takes no name it has no use
    // for - the same thing the scalar store does with a base it prints once.
    check(!contains(emitMetal(builder.graph()), "uint t0 = (gid * 4u);"));
    check(contains(emitMetal(builder.graph()),
                   "*((device packed_float4*) (buffer0 + (gid * 4u))) = t0;"));

    expectGlslCompiles(builder.graph());
};

// The integer outputs take the wide store on exactly the terms the float ones
// do, down to the packed pointer Metal reinterprets through.
auto tCodegenWideUIntStore = test("GPU/codegenWideUIntStore") = []
{
    auto builder = ShaderBuilder {};

    auto input = builder.uintInputBuffer();
    auto output = builder.uintOutputBuffer();
    auto i = builder.threadId();

    builder.write4(output, i, input.read4(i) + 1u);

    check(contains(emitMetal(builder.graph()),
                   "*((device packed_uint4*) (buffer1 + t0)) = t1;"));

    for (const auto& dialect: {Dialect {emitHlsl(builder.graph()), false},
                               Dialect {emitGlsl(builder.graph()), true}})
    {
        check(contains(dialect.source, "buffer1[t0] = (t1).x;"));
        check(contains(dialect.source, "buffer1[t0 + 3u] = (t1).w;"));
        check(!contains(dialect.source, "packed_uint4"));
    }

    auto pairs = ShaderBuilder {};
    auto pairIndex = pairs.threadId();

    pairs.write2(pairs.uintOutputBuffer(), pairIndex, uint2(pairIndex, 1u));

    check(contains(emitMetal(pairs.graph()), "packed_uint2"));
    check(!contains(emitMetal(pairs.graph()), "packed_uint4"));

    expectGlslCompiles(builder.graph());
    expectGlslCompiles(pairs.graph());
};

// The packed wide stores are the wide store with the packing in front of it:
// four halves are two words and sixteen bytes are four, so each leaves in one
// store at the index its own read counts in.
auto tCodegenWidePackedStores = test("GPU/codegenWidePackedStores") = []
{
    auto halves = ShaderBuilder {};
    auto weights = halves.inputBuffer();
    auto halfOutput = halves.outputBuffer();
    auto i = halves.threadId();

    halves.writeHalf4(halfOutput, i, weights.readHalf4(i));

    check(contains(emitMetal(halves.graph()),
                   "*((device packed_float2*) (buffer1 + t0)) = t"));
    check(contains(emitMetal(halves.graph()), "as_type<float>(eacpPackHalf2("));

    auto hlsl = emitHlsl(halves.graph());

    check(contains(hlsl, "asfloat(eacpPackHalf2("));
    check(countOccurrences(hlsl, "buffer1[t0") == 2);

    auto bytes = ShaderBuilder {};
    auto quantized = bytes.inputBuffer();
    auto byteOutput = bytes.outputBuffer();
    auto block = bytes.threadId();
    auto values = quantized.readInt8x16(block);

    bytes.writeInt8x16(byteOutput,
                       block,
                       toInt(values.a),
                       toInt(values.b),
                       toInt(values.c),
                       toInt(values.d));

    check(contains(emitMetal(bytes.graph()),
                   "*((device packed_float4*) (buffer1 + t0)) = t"));
    check(!contains(emitMetal(bytes.graph()), "buffer1[t0"));
    check(countOccurrences(emitGlsl(bytes.graph()), "buffer1[t0") == 4);

    expectGlslCompiles(halves.graph());
    expectGlslCompiles(bytes.graph());
};

// A storage buffer read from a render stage: the same InputBuffer a kernel
// subscripts, declared by a graph with no stores at all, so the shader is a
// vertex/fragment pair rather than a kernel. What it buys is the indexed read a
// vertex attribute cannot do - the shader picks the element, instead of the
// input assembler handing it one.
auto tCodegenFragmentBufferRead = test("GPU/codegenFragmentBufferRead") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto palette = builder.inputBuffer();
    auto record = builder.uniform<UInt>();

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(palette.read3(record), 1.0f));

    auto metal = emitMetal(builder.graph());

    // Declared on the stage that reads it and nowhere else: the vertex function
    // only builds a position, so a buffer parameter there would be dead weight
    // the caller still has to bind.
    check(contains(metal,
                   Strings::format("device const float* buffer0 [[buffer({})]]",
                                   RenderPass::bufferBase)));
    check(countOccurrences(metal, "device const float* buffer0") == 1);
    check(metal.find("fragmentMain") < metal.find("device const float* buffer0"));

    // Read-only in a render stage, whatever a kernel would have got: there is
    // no writable buffer on this side.
    check(!contains(metal, "device float* buffer0"));

    // An HLSL global is visible to both functions, so it is declared once
    // outside either - above every texture register, which is what the render
    // root signature's buffer SRVs are declared at.
    auto hlsl = emitHlsl(builder.graph());
    check(
        contains(hlsl,
                 Strings::format("StructuredBuffer<float> buffer0 : register(t{});",
                                 RenderPass::bufferRegisterBase)));
    check(!contains(hlsl, "RWStructuredBuffer"));

    // A GLSL storage block takes no instance name, so its elements are a global.
    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl,
                   Strings::concat("layout(std430, set = 0, binding = ",
                                   vulkanBufferBinding(0),
                                   ") readonly buffer Buffer0\n{\n    float "
                                   "buffer0[];\n};")));
    check(!contains(glsl, "} buffer0;"));

    for (const auto& dialect: {Dialect {hlsl, false}, Dialect {glsl, true}})
    {
        auto vec3 = std::string(dialect.spell(ValueType::Float3));

        check(contains(dialect.source, "uint t0 = (uniforms.u0 * 3u);"));
        check(contains(dialect.source,
                       vec3 + "(buffer0[t0], buffer0[t0 + 1u], buffer0[t0 + 2u])"));
    }

    check(contains(metal, "uint t0 = (uniforms.u0 * 3u);"));
    check(
        contains(metal, "float3(*((device const packed_float3*) (buffer0 + t0)))"));

    expectGlslCompiles(builder.graph());
};

// The vertex stage reads one too, and gets its own parameter. Nothing about the
// binding is fragment-specific - which is what lets a vertex shader place a
// per-instance record it looked up rather than one it was handed.
auto tCodegenVertexBufferRead = test("GPU/codegenVertexBufferRead") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto offsets = builder.inputBuffer();
    auto record = builder.uniform<UInt>();

    builder.position(float4(position + offsets.read2(record), 0.0f, 1.0f));
    builder.fragment(float4(builder.constant(1.0f), 1.0f, 1.0f, 1.0f));

    auto metal = emitMetal(builder.graph());

    check(contains(metal,
                   Strings::format("device const float* buffer0 [[buffer({})]]",
                                   RenderPass::bufferBase)));
    check(countOccurrences(metal, "device const float* buffer0") == 1);
    check(metal.find("device const float* buffer0") < metal.find("fragmentMain"));

    expectGlslCompiles(builder.graph());
};

// Both stages reading one buffer declare it once each, and the fragment stage's
// parameter list keeps textures and buffers in their own index spaces.
auto tCodegenBothStagesReadBuffer = test("GPU/codegenBothStagesReadBuffer") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto data = builder.inputBuffer();
    auto record = builder.uniform<UInt>();

    builder.position(float4(position * data[record], 0.0f, 1.0f));
    builder.fragment(float4(data[record + 1u], 0.0f, 0.0f, 1.0f));

    auto metal = emitMetal(builder.graph());
    check(countOccurrences(metal, "device const float* buffer0") == 2);

    auto hlsl = emitHlsl(builder.graph());
    check(countOccurrences(hlsl, "StructuredBuffer<float> buffer0") == 1);

    expectGlslCompiles(builder.graph());
};

// The integer vocabulary: the literal, the operators no float has, and the two
// explicit crossings between int and float arithmetic. All of it spells
// identically in MSL and HLSL, so both backends are checked against the same
// text. Pure string generation.
auto tCodegenIntegerOperators = test("GPU/codegenIntegerOperators") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    auto index = toInt(carried.x() * 4.0f) & 3;
    auto scrambled = ((index << 2) | (index >> 1)) ^ ~index;
    auto shade = toFloat(scrambled % 5) * 0.2f;

    builder.fragment(float4(shade, shade, shade, 1.0f));

    for (const auto& dialect: everyDialect(builder.graph()))
    {
        const auto& source = dialect.source;

        // An int literal carries no suffix - unlike a uint's - and the
        // truncating cast is a constructor-style one in all three languages.
        check(contains(
            source, "int t0 = (int(((" + dialect.varying(0) + ").x * 4.0)) & 3);"));

        // The two shifts, which are the only operators here that do not fit in
        // the char the graph carries an operator in.
        check(contains(source, "(t0 << 2)"));
        check(contains(source, "(t0 >> 1)"));

        check(contains(source, "(~(t0))"));
        check(contains(source, "float("));
    }

    // GLSL leaves % undefined when either operand is negative, so that arm
    // writes the truncating remainder out of the division.
    auto metal = emitMetal(builder.graph());
    check(contains(metal, "% 5)"));
    check(contains(emitHlsl(builder.graph()), "% 5)"));

    auto glsl = emitGlsl(builder.graph());
    check(!contains(glsl, "% 5)"));
    check(contains(glsl, " - (((((t0 << 2) | (t0 >> 1)) ^ (~(t0))) / 5) * 5))"));

    expectGlslCompiles(builder.graph());
};

// An Int crosses from the CPU, which is what separates it from a Bool and from
// the small matrices: MSL and HLSL both give a signed integer four bytes and
// pack it exactly where they pack a float, so the block needs no padding to
// reconcile them and a shader can be handed an index rather than a float to
// truncate. Pure string generation.
auto tCodegenIntegerUniform = test("GPU/codegenIntegerUniform") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto first = builder.uniform<Int>();
    auto scale = builder.uniform<Float>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    auto shade = toFloat(first + 1) * scale * carried.x();
    builder.fragment(float4(shade, shade, shade, 1.0f));

    for (const auto& dialect: everyDialect(builder.graph()))
    {
        check(contains(dialect.source, "int u0;"));
        check(contains(dialect.source, "float u1;"));
        check(contains(dialect.source, "float((uniforms.u0 + 1))"));

        // Two four-byte scalars in a row: all three rule sets agree on where the
        // second one lands, so nothing is padded between them.
        check(!contains(dialect.source, "pad"));
    }

    // And the CPU block is what the two of them add up to.
    auto types = Vector<ValueType> {};
    types.add(ValueType::Int);
    types.add(ValueType::Float);

    auto offsets = uniformOffsets(types);
    check(offsets[0] == 0);
    check(offsets[1] == 4);

    expectGlslCompiles(builder.graph());
};

// A constant array is declared once at the top of the stage that subscripts it,
// and nowhere else: not in the vertex function, which never reads it. Pure
// string generation.
auto tCodegenConstantArray = test("GPU/codegenConstantArray") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    auto palette = builder.array(float3(builder.constant(0.1f), 0.1f, 0.2f),
                                 float3(builder.constant(0.9f), 0.4f, 0.2f),
                                 float3(builder.constant(0.2f), 0.8f, 0.6f),
                                 float3(builder.constant(1.0f), 0.9f, 0.7f));

    auto index = toInt(carried.x() * 4.0f) & 3;
    auto picked = palette[index];

    builder.fragment(float4(picked * 0.5f + picked * 0.5f + palette[0], 1.0f));

    for (const auto& dialect: everyDialect(builder.graph()))
    {
        const auto& source = dialect.source;

        // GLSL cannot say const here: an element may be computed from a uniform,
        // and a const there has to be a constant expression.
        auto vec3 = std::string(dialect.spell(ValueType::Float3));
        auto qualifier = std::string(dialect.glsl ? "" : "const ");

        auto declaration = qualifier + vec3 + " a0[4] = {" + vec3
                           + "(0.1, 0.1, 0.2), " + vec3 + "(0.9, 0.4, 0.2), " + vec3
                           + "(0.2, 0.8, 0.6), " + vec3 + "(1.0, 0.9, 0.7)};";

        auto read = vec3 + " t0 = (a0[(int(((" + dialect.varying(0)
                    + ").x * 4.0)) & 3)] * 0.5);";

        check(countOccurrences(source, declaration) == 1);

        // The subscript and the scale above it are one pure expression written
        // twice, so they collapse to a single name: the array is indexed once
        // and the multiply runs once, whatever the shader spelled.
        check(countOccurrences(source, read) == 1);
        check(countOccurrences(source, "t0") == 3);

        // The literal subscript, and the declaration before either read.
        check(contains(source, "a0[0]"));
        check(source.find(declaration) < source.find(read));

        check(source.find(dialect.fragmentStage()) < source.find(declaration));
    }

    expectGlslCompiles(builder.graph());
};

// The integer vectors: built out of a coordinate, taken apart by component, put
// back together, and carrying the operators only an integer has - all of it
// componentwise. Both languages spell the type and every operation on it the
// same way, so both backends are checked against the same text. Pure string
// generation.
auto tCodegenIntegerVectors = test("GPU/codegenIntegerVectors") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    // The whole vector crosses in one cast, not a component at a time.
    auto cell = toInt(carried * 16.0f);

    // Componentwise against another vector, against a broadcast literal, and
    // the shift no float has.
    auto wrapped = (cell & 7) + int2(cell.y(), cell.x());
    auto shifted = wrapped << 1;

    auto shade = toFloat(shifted.x() + shifted.y()) * 0.01f;
    auto tint = toFloat(-cell) * 0.001f;

    builder.fragment(float4(shade + tint.x(), shade, shade, 1.0f));

    for (const auto& dialect: everyDialect(builder.graph()))
    {
        const auto& source = dialect.source;
        auto ivec2 = std::string(dialect.spell(ValueType::Int2));
        auto vec2 = std::string(dialect.spell(ValueType::Float2));

        // The whole vector crosses in one cast rather than a component at a
        // time, which is what keeps the coordinate behind it recorded once.
        check(contains(source,
                       ivec2 + " t0 = " + ivec2 + "((" + dialect.varying(0)
                           + " * 16.0));"));

        // The mask broadcasts the literal, the constructor takes two integer
        // components, and the shift is the operator no float has.
        check(contains(source,
                       ivec2 + " t1 = (((t0 & 7) + " + ivec2
                           + "((t0).y, (t0).x)) << 1);"));

        // A component of an integer vector is an integer, so the crossing back
        // into float arithmetic is still spelled out.
        check(contains(source, "float(((t1).x + (t1).y))"));

        // And the whole vector crosses back in one piece too.
        check(contains(source, vec2 + "((-(t0)))"));
    }

    expectGlslCompiles(builder.graph());
};

// The componentwise comparison and what collapses it. This is the pair that
// makes the boolean vector worth having: `<` on two vectors is a mask in both
// languages, and all()/any() is the only thing that turns one into a condition
// a branch or a select can take. Pure string generation.
auto tCodegenVectorComparison = test("GPU/codegenVectorComparison") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto limit = builder.uniform<Float2>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    auto inside = carried < limit;
    auto outside = !inside;

    auto lit = select(all(inside), 1.0f, 0.25f);
    auto edge = select(any(outside), 0.5f, 0.0f);

    builder.fragment(float4(lit, edge, lit, 1.0f));

    // GLSL reserves the operator for scalars and spells the mask as a function.
    for (const auto& source: {emitMetal(builder.graph()), emitHlsl(builder.graph())})
    {
        // The comparison is the operator itself, and its result is a mask of
        // the operands' width rather than a scalar.
        check(contains(source, "bool2 t0 = (input.v0 < uniforms.u0);"));

        check(contains(source, "any((!(t0)))"));

        // And the mask reaches a select only through a collapse - the whole
        // reason for having the type at all.
        check(contains(source, "all(t0) ?"));
    }

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "bvec2 t0 = lessThan(vary0, uniforms.u0);"));
    check(contains(glsl, "any(not(t0))"));
    check(contains(glsl, "all(t0) ?"));

    check(!contains(glsl, "(vary0 < uniforms.u0)"));
    check(!contains(glsl, "(!(t0))"));

    expectGlslCompiles(builder.graph());
};

// An Int2 crosses from the CPU where a Bool2 does not, and packs exactly where
// a Float2 does - so the block needs no padding to reconcile the two backends,
// and a shader can be handed a grid cell rather than a pair of floats to
// truncate. Pure string generation.
auto tCodegenIntegerVectorUniform = test("GPU/codegenIntegerVectorUniform") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto origin = builder.uniform<Int2>();
    auto scale = builder.uniform<Float>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    auto cell = toInt(carried * 16.0f) - origin;
    auto shade = toFloat(cell.x() + cell.y()) * scale;

    builder.fragment(float4(shade, shade, shade, 1.0f));

    for (const auto& dialect: everyDialect(builder.graph()))
    {
        check(contains(dialect.source,
                       std::string(dialect.spell(ValueType::Int2)) + " u0;"));
        check(contains(dialect.source, "float u1;"));
        check(contains(dialect.source, "- uniforms.u0)"));

        // An eight-byte value followed by a four-byte one: all three rule sets
        // agree on where the second lands, so nothing is padded between them.
        check(!contains(dialect.source, "pad"));
    }

    auto types = Vector<ValueType> {};
    types.add(ValueType::Int2);
    types.add(ValueType::Float);

    auto offsets = uniformOffsets(types);
    check(offsets[0] == 0);
    check(offsets[1] == 8);

    expectGlslCompiles(builder.graph());
};

// A shared-memory reduction kernel end to end in text: the threadgroup tile,
// the local and group ids in the entry signature, the barrier - and the guard
// that is not there. A kernel that barriers gets no early return, because a
// barrier below a return some threads took is undefined on both backends;
// what bounds its loads instead is gridCount(), the same value the guard
// would have read.
auto tCodegenComputeSharedReduction = test("GPU/codegenComputeSharedReduction") = []
{
    auto builder = ShaderBuilder {};

    auto input = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto gid = builder.threadId();
    auto lid = builder.localId();
    auto group = builder.groupId();
    auto tile = builder.shared<Float>(64);

    auto value = builder.var(0.0f);
    builder.ifThen(gid < builder.gridCount(), [&] { value = input[gid]; });
    builder.write(tile, lid, value.get());
    builder.barrier();

    builder.ifThen(lid < 32u,
                   [&] { builder.write(tile, lid, tile[lid] + tile[lid + 32u]); });
    builder.barrier();

    builder.ifThen(lid == 0u, [&] { builder.write(output, group, tile[0u]); });

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "uint lid [[thread_position_in_threadgroup]]"));
    check(contains(metal, "uint tgid [[threadgroup_position_in_grid]]"));
    check(contains(metal, "threadgroup float s0[64];"));
    check(contains(metal, "threadgroup_barrier(mem_flags::mem_threadgroup);"));
    check(!contains(metal, "return;"));
    check(contains(metal, "if (gid < uniforms.count)"));
    check(contains(metal, "s0[lid] = v0;"));
    check(contains(metal, "s0[lid] = (s0[lid] + s0[(lid + 32u)]);"));
    check(contains(metal, "buffer1[tgid] = s0[0u];"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "groupshared float s0[64];"));
    check(contains(hlsl, "uint3 localThread : SV_GroupThreadID"));
    check(contains(hlsl, "uint3 groupIndex : SV_GroupID"));
    check(contains(hlsl, "uint lid = localThread.x;"));
    check(contains(hlsl, "uint tgid = groupIndex.x;"));
    check(contains(hlsl, "GroupMemoryBarrierWithGroupSync();"));
    check(!contains(hlsl, "return;"));
    check(contains(hlsl, "s0[lid] = (s0[lid] + s0[(lid + 32u)]);"));
    check(contains(hlsl, "buffer1[tgid] = s0[0u];"));

    // The GLSL barrier is two calls: memory, then execution.
    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "shared float s0[64];"));
    check(contains(glsl, "    uint lid = gl_LocalInvocationID.x;"));
    check(contains(glsl, "    uint tgid = gl_WorkGroupID.x;"));
    check(countOccurrences(glsl, "    memoryBarrierShared();\n    barrier();\n")
          == 2);
    check(!contains(glsl, "return;"));
    check(contains(glsl, "s0[lid] = (s0[lid] + s0[(lid + 32u)]);"));
    check(contains(glsl, "buffer1[tgid] = s0[0u];"));

    // A global, not a body-scope local: every thread in the group must see it.
    check(glsl.find("shared float s0[64];") < glsl.find("void main()"));

    expectGlslCompiles(builder.graph());
};

// A name computed from shared memory does not survive a barrier: what the
// tile held before other threads' stores were published is not what it holds
// after, so the emitter re-reads rather than reusing the local - the same
// rule an assignment imposes on the names that read its variable.
auto tCodegenComputeSharedNamesRetire =
    test("GPU/codegenComputeSharedNamesRetire") = []
{
    auto builder = ShaderBuilder {};

    auto output = builder.outputBuffer();
    auto gid = builder.threadId();
    auto lid = builder.localId();
    auto tile = builder.shared<Float>(64);

    builder.write(tile, lid, toFloat(gid));
    builder.barrier();

    // Used twice, so it takes a name.
    auto sum = tile[lid] + 1.0f;
    builder.write(output, gid, sum * sum);

    builder.barrier();

    // The same handle used twice again: the pre-barrier name is gone, so the
    // element is read - and named - afresh.
    builder.write(output, gid + 1u, sum * sum);

    auto metal = emitMetal(builder.graph());
    check(countOccurrences(metal, "s0[lid] + 1.0") == 2);
    check(contains(metal, "float t0 = (s0[lid] + 1.0);"));
    check(contains(metal, "float t1 = (s0[lid] + 1.0);"));
    check(contains(metal, "buffer0[gid] = (t0 * t0);"));
    check(contains(metal, "buffer0[(gid + 1u)] = (t1 * t1);"));

    expectGlslCompiles(builder.graph());
};

// The 2D siblings and a wide element type: localPosition()/groupPosition()
// ride the pair scaffolding exactly as threadPosition() does, and a shared
// array of float4 declares its element type verbatim - it never crosses the
// CPU boundary, so there is no scalar-layout contract to decompose it into.
auto tCodegenComputeShared2DFloat4 = test("GPU/codegenComputeShared2DFloat4") = []
{
    auto builder = ShaderBuilder {};

    auto input = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto position = builder.threadPosition();
    auto local = builder.localPosition();
    auto group = builder.groupPosition();
    auto tile = builder.shared<Float4>(64);

    auto flatLocal = local.y * 8u + local.x;
    builder.write(
        tile, flatLocal, input.read4(position.y * builder.gridWidth() + position.x));
    builder.barrier();

    auto picked = tile[group.x % 8u + group.y];
    builder.write(output, position.y * builder.gridWidth() + position.x, picked);

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "uint2 lid [[thread_position_in_threadgroup]]"));
    check(contains(metal, "uint2 tgid [[threadgroup_position_in_grid]]"));
    check(contains(metal, "threadgroup float4 s0[64];"));
    check(contains(metal, "s0[((lid.y * 8u) + lid.x)] = "));
    check(contains(metal, "uniforms.width"));
    check(!contains(metal, "return;"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "groupshared float4 s0[64];"));
    check(contains(hlsl, "uint2 lid = localThread.xy;"));
    check(contains(hlsl, "uint2 tgid = groupIndex.xy;"));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "shared vec4 s0[64];"));
    check(contains(glsl, "    uvec2 lid = gl_LocalInvocationID.xy;"));
    check(contains(glsl, "    uvec2 tgid = gl_WorkGroupID.xy;"));
    check(contains(glsl, "s0[((lid.y * 8u) + lid.x)] = "));
    check(!contains(glsl, "return;"));

    expectGlslCompiles(builder.graph());
};

// GLSL's atomicAdd returns the old value like MSL's fetch-add, so unlike
// InterlockedAdd it needs no name declared ahead of the call.
auto tCodegenGlslAtomics = test("GPU/codegenGlslAtomics") = []
{
    auto builder = ShaderBuilder {};

    auto counter = builder.atomicBuffer();
    auto output = builder.outputBuffer();
    auto id = builder.threadId();
    auto ticket = builder.atomicAdd(counter, 0u, 1u);

    builder.write(output, id, toFloat(ticket) + toFloat(counter.load(0u)));

    auto glsl = emitGlsl(builder.graph());

    check(contains(glsl,
                   Strings::concat("layout(std430, set = 0, binding = ",
                                   vulkanComputeBufferBinding(0),
                                   ") buffer Buffer0\n{\n    uint buffer0[];\n};")));
    check(contains(glsl, "    uint v0 = atomicAdd(buffer0[0u], 1u);\n"));
    check(contains(glsl, "float(buffer0[0u])"));

    check(!contains(glsl, "uint v0;\n"));

    check(!contains(glsl, "readonly buffer Buffer0"));
    check(contains(glsl, "buffer Buffer1\n{\n    float buffer1[];\n};"));

    expectGlslCompiles(builder.graph());
};

// log10 is a builtin in MSL and HLSL but has no GLSL name, so there it is
// renamed to a helper; erf and erfc take the polynomial helper everywhere.
auto tCodegenGlslIntrinsicHelpers = test("GPU/codegenGlslIntrinsicHelpers") = []
{
    auto builder = ShaderBuilder {};

    auto input = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto i = builder.threadId();
    auto x = input[i];
    auto v = input.read4(i);

    builder.write(output,
                  i,
                  erf(x) + erfc(x) + log10(x) + sinh(x) + cosh(x) + tanh(x)
                      + erf(v).x() + erfc(v).y() + log10(v).z());

    const auto& graph = builder.graph();
    auto glsl = emitGlsl(graph);

    check(contains(glsl, "float eacpErf(float x)"));
    check(contains(glsl, "vec4 eacpErf(vec4 x)"));
    check(contains(glsl, "float eacpErfc(float x)"));
    check(contains(glsl, "vec4 eacpErfc(vec4 x)"));
    check(contains(glsl, "float eacpLog10(float x)"));
    check(contains(glsl, "vec4 eacpLog10(vec4 x)"));
    check(contains(glsl, "eacpLog10("));
    check(contains(glsl, "sinh("));
    check(contains(glsl, "cosh("));
    check(contains(glsl, "tanh("));

    check(!contains(glsl, "float2"));
    check(!contains(glsl, "float4"));
    check(!contains(glsl, "log10("));

    check(!contains(emitMetal(graph), "eacpLog10"));
    check(!contains(emitHlsl(graph), "eacpLog10"));
    check(contains(emitMetal(graph), "log10("));
    check(contains(emitHlsl(graph), "log10("));

    expectGlslCompiles(graph);
};

// GLSL's unpackHalf2x16 and packHalf2x16 do in one builtin what MSL spells as a
// bitcast through half2 and HLSL as f16tof32/f32tof16.
auto tCodegenGlslHalfHelpers = test("GPU/codegenGlslHalfHelpers") = []
{
    auto builder = ShaderBuilder {};

    auto weights = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto i = builder.threadId();

    builder.write(output, i, weights.readHalf(i));
    builder.write(output, i + 1u, asFloat(packHalf2(weights.readHalf2(i))));
    builder.writeHalf2(output, i + 2u, weights.readHalf2(i + 1u));

    const auto& graph = builder.graph();
    auto glsl = emitGlsl(graph);

    check(contains(glsl, "float eacpReadHalf(uint bits, uint parity)"));
    check(contains(glsl, "unpackHalf2x16(bits >> (16u * parity)).x"));
    check(contains(glsl, "vec2 eacpUnpackHalf2(uint bits)"));
    check(contains(glsl, "uint eacpPackHalf2(vec2 values)"));
    check(contains(glsl, "packHalf2x16(values)"));
    check(contains(glsl, "uintBitsToFloat("));
    check(contains(glsl, "floatBitsToUint("));

    check(!contains(glsl, "as_type"));
    check(!contains(glsl, "f16tof32"));
    check(!contains(glsl, "float2"));

    expectGlslCompiles(graph);
};

// The bf16 family has no builtin in any of the three, so all that differs is
// how each spells a bitcast - uintBitsToFloat here, as_type on MSL, asfloat on
// HLSL - and the arithmetic around it is the same integer arithmetic
// everywhere, which is what makes the narrowing bit-identical.
auto tCodegenGlslBFloat16Helpers = test("GPU/codegenGlslBFloat16Helpers") = []
{
    auto builder = ShaderBuilder {};

    auto weights = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto i = builder.threadId();

    builder.write(output, i, weights.readBFloat16(i));

    builder.write(
        output, i + 1u, asFloat(packBFloat16x2(weights.readBFloat16x2(i))));

    builder.writeBFloat16x2(output, i + 2u, weights.readBFloat16x2(i + 1u));

    const auto& graph = builder.graph();
    auto glsl = emitGlsl(graph);

    check(contains(glsl, "float eacpReadBFloat16(uint bits, uint parity)"));
    check(contains(glsl, "uintBitsToFloat((bits >> (16u * parity)) << 16u)"));
    check(contains(glsl, "vec2 eacpUnpackBFloat16x2(uint bits)"));
    check(contains(glsl, "uint eacpPackBFloat16x2(vec2 values)"));
    check(contains(glsl, "uintBitsToFloat(bits << 16u)"));
    check(contains(glsl, "floatBitsToUint(values.x)"));
    check(contains(glsl, "low + 0x7fffu + ((low >> 16u) & 1u)"));

    check(!contains(glsl, "as_type"));
    check(!contains(glsl, "asfloat"));
    check(!contains(glsl, "float2"));

    // Nothing here reaches for fp16, whose five exponent bits cannot hold
    // bf16's range.
    check(!contains(glsl, "Half2x16"));

    expectGlslCompiles(graph);
};

// The int8 reads, per backend. Nothing here is a builtin anywhere, and the
// arithmetic is integer arithmetic all three define the same way - which is why
// one helper string serves Metal and DirectX, and why the GLSL differs only in
// its type names.
auto tCodegenInt8Helpers = test("GPU/codegenInt8ReadHelpers") = []
{
    auto builder = ShaderBuilder {};

    auto weights = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto i = builder.threadId();

    builder.write(output, i, weights.readInt8(i));
    builder.write(output, i + 1u, weights.readUInt8(i));
    builder.write(output, i + 2u, weights.readInt8x4(i));
    builder.write(output, i + 3u, weights.readUInt8x4(i));
    builder.writeInt8x4(output, i + 4u, toInt(weights.readInt8x4(i)));
    builder.writeUInt8x4(output, i + 5u, toUInt(weights.readUInt8x4(i)));

    const auto& graph = builder.graph();
    auto metal = emitMetal(graph);
    auto hlsl = emitHlsl(graph);
    auto glsl = emitGlsl(graph);

    // The scalar reads count bytes, so the word and the byte within it are
    // computed at the call site and the helper is handed both. Both reads name
    // the same word of the same read-only buffer, so the graph hands them one
    // node and the load happens once for the two of them - as it does for the
    // four record reads below, which all name element gid.
    for (const auto& source: {metal, hlsl, glsl})
    {
        check(contains(source, "float t0 = buffer0[(gid / 4u)];"));
        check(contains(source, "uint t1 = (gid % 4u);"));
        check(countOccurrences(source, "buffer0[(gid / 4u)]") == 1);
        check(countOccurrences(source, "buffer0[gid]") == 1);

        check(contains(source, "float eacpReadInt8(uint bits, uint byteIndex)"));
        check(contains(source, "uint value = (bits >> (8u * byteIndex)) & 0xffu;"));
        check(contains(source, "return float(value ^ 0x80u) - 128.0;"));
        check(contains(source, "float eacpReadUInt8(uint bits, uint byteIndex)"));

        // The sign extension, which is the one thing that has to be the same
        // arithmetic everywhere rather than each dialect's own cast.
        check(contains(source, "float((bits & 0xffu) ^ 0x80u) - 128.0"));
        check(!contains(source, "char4"));
    }

    check(contains(metal, "float4 eacpUnpackInt8x4(uint bits)"));
    check(contains(metal, "float4 eacpUnpackUInt8x4(uint bits)"));
    check(contains(metal, "uint eacpPackInt8x4(int4 values)"));
    check(contains(metal, "uint eacpPackUInt8x4(uint4 values)"));
    check(contains(metal, "as_type<float>(eacpPackInt8x4(int4("));

    check(contains(hlsl, "float4 eacpUnpackInt8x4(uint bits)"));
    check(contains(hlsl, "float4 eacpUnpackUInt8x4(uint bits)"));
    check(contains(hlsl, "uint eacpPackInt8x4(int4 values)"));
    check(contains(hlsl, "uint eacpPackUInt8x4(uint4 values)"));
    check(contains(hlsl, "asfloat(eacpPackInt8x4(int4("));
    check(!contains(hlsl, "as_type"));

    check(contains(glsl, "vec4 eacpUnpackInt8x4(uint bits)"));
    check(contains(glsl, "vec4 eacpUnpackUInt8x4(uint bits)"));
    check(contains(glsl, "uint eacpPackInt8x4(ivec4 values)"));
    check(contains(glsl, "uint eacpPackUInt8x4(uvec4 values)"));
    check(contains(glsl, "uintBitsToFloat(eacpPackInt8x4(ivec4("));
    check(!contains(glsl, "as_type"));
    check(!contains(glsl, "asfloat"));
    check(!contains(glsl, "float4"));

    // The packer masks in the signed domain before it converts, so the
    // conversion it does make is of a value in 0..255.
    for (const auto& source: {metal, hlsl, glsl})
        check(contains(source, "uint(values.x & 0xff) | (uint(values.y & 0xff)"));

    expectGlslCompiles(graph);
};

// The nibble reads. Eight values come out of one word as two float4s over one
// load, the high half being the low half of the word shifted down sixteen -
// which is a shift node in the graph rather than a second helper.
auto tCodegenInt4Helpers = test("GPU/codegenInt4ReadHelpers") = []
{
    auto builder = ShaderBuilder {};

    auto weights = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto i = builder.threadId();

    auto signedNibbles = weights.readInt4x8(i);
    auto unsignedNibbles = weights.readUInt4x8(i);

    builder.write(output, i * 4u, signedNibbles.low);
    builder.write(output, i * 4u + 1u, signedNibbles.high);
    builder.write(output, i * 4u + 2u, unsignedNibbles.low);
    builder.write(output, i * 4u + 3u, unsignedNibbles.high);

    const auto& graph = builder.graph();
    auto metal = emitMetal(graph);
    auto hlsl = emitHlsl(graph);
    auto glsl = emitGlsl(graph);

    for (const auto& source: {metal, hlsl, glsl})
    {
        // One definition and two calls for each of the two, which is what says
        // the high half reuses the low half's helper.
        check(countOccurrences(source, "eacpUnpackInt4x4(") == 3);
        check(countOccurrences(source, "eacpUnpackUInt4x4(") == 3);

        // Two's complement over [-8, 7], written as the same exclusive-or and
        // subtraction the byte reads use.
        check(contains(source, "float((bits & 0xfu) ^ 0x8u) - 8.0"));

        // The high half is that same helper over the word shifted down
        // sixteen, and the word is fetched once for the four values either
        // side of the shift - which is the whole reason the pair comes back
        // from one call rather than from a Low and a High.
        check(contains(source, "eacpUnpackInt4x4((t3 >> 16u))"));
        check(contains(source, "eacpUnpackUInt4x4((t8 >> 16u))"));

        // Once for all eight, in fact: the signed read and the unsigned one
        // name the same element of the same read-only buffer, so the graph
        // hands them one load and each bitcasts what it brought back.
        check(countOccurrences(source, "buffer0[gid]") == 1);
    }

    check(contains(metal, "float4 eacpUnpackInt4x4(uint bits)"));
    check(contains(metal, "float4 eacpUnpackUInt4x4(uint bits)"));
    check(contains(metal, "float t2 = buffer0[gid];"));
    check(contains(metal, "uint t3 = as_type<uint>(t2);"));

    check(contains(hlsl, "float4 eacpUnpackInt4x4(uint bits)"));
    check(contains(hlsl, "uint t3 = asuint(t2);"));

    check(contains(glsl, "vec4 eacpUnpackInt4x4(uint bits)"));
    check(contains(glsl, "vec4 eacpUnpackUInt4x4(uint bits)"));
    check(contains(glsl, "uint t3 = floatBitsToUint(t2);"));
    check(!contains(glsl, "float4"));

    expectGlslCompiles(graph);
};

// Sixteen bytes in one load. This is the whole claim readInt8x16 makes, so it
// is the emitted text the test pins rather than the values, which the device
// suite covers: one packed vector load into a local, and the four words as four
// swizzles of it.
//
// It matters because nothing downstream would catch it going wrong. Four
// subscripts of four consecutive addresses is still correct arithmetic - it just
// issues four loads where the point of storing weights as bytes was to issue
// one, and the kernel goes back to being bound by how fast it can ask for
// memory. The graph's sharing does not reach that: four addresses are four
// values however read-only the buffer is, so it is the single record node that
// makes this one load, not a compiler noticing anything.
auto tCodegenWideInt8Reads = test("GPU/codegenWideInt8Reads") = []
{
    auto builder = ShaderBuilder {};

    auto weights = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto i = builder.threadId();

    auto quad = weights.readInt8x16(i);

    builder.write(output, i * 4u, quad.a);
    builder.write(output, i * 4u + 1u, quad.b);
    builder.write(output, i * 4u + 2u, quad.c);
    builder.write(output, i * 4u + 3u, quad.d);

    const auto& graph = builder.graph();
    auto metal = emitMetal(graph);
    auto hlsl = emitHlsl(graph);
    auto glsl = emitGlsl(graph);

    // Sixteen bytes through a packed_uint4-shaped pointer, once, and no
    // element subscript of the weights anywhere.
    check(contains(
        metal,
        "float4 t2 = float4(*((device const packed_float4*) (buffer0 + t0)));"));
    check(countOccurrences(metal, "buffer0 + t0") == 1);
    check(!contains(metal, "buffer0["));

    // And the four words are swizzles of that one local rather than four
    // reads - which is what makes the load count one rather than four.
    check(contains(metal, "eacpUnpackInt8x4(as_type<uint>((t2).x))"));
    check(contains(metal, "eacpUnpackInt8x4(as_type<uint>((t2).y))"));
    check(contains(metal, "eacpUnpackInt8x4(as_type<uint>((t2).z))"));
    check(contains(metal, "eacpUnpackInt8x4(as_type<uint>((t2).w))"));

    // One definition and four calls.
    check(countOccurrences(metal, "eacpUnpackInt8x4(") == 5);

    // The other two spell the record as the componentwise construct read4
    // already emits there, for the reason ExprKind::BufferVectorRead gives: a
    // StructuredBuffer<float> and an std430 block of floats have no way to
    // reinterpret themselves. Four subscripts, not sixteen, and still one
    // widening per word.
    check(contains(hlsl,
                   "float4 t2 = float4(buffer0[t0], buffer0[t0 + 1u], "
                   "buffer0[t0 + 2u], buffer0[t0 + 3u]);"));
    check(countOccurrences(hlsl, "buffer0[t0") == 4);
    check(contains(hlsl, "eacpUnpackInt8x4(asuint((t2).x))"));
    check(contains(hlsl, "eacpUnpackInt8x4(asuint((t2).w))"));
    check(countOccurrences(hlsl, "eacpUnpackInt8x4(") == 5);

    check(contains(glsl,
                   "vec4 t2 = vec4(buffer0[t0], buffer0[t0 + 1u], "
                   "buffer0[t0 + 2u], buffer0[t0 + 3u]);"));
    check(countOccurrences(glsl, "buffer0[t0") == 4);
    check(contains(glsl, "eacpUnpackInt8x4(floatBitsToUint((t2).x))"));
    check(contains(glsl, "eacpUnpackInt8x4(floatBitsToUint((t2).w))"));
    check(!contains(glsl, "float4"));

    expectGlslCompiles(graph);
};

// Eight bytes in one load, which is the same eight bytes readBFloat16x4 fetches
// - so an int8 walk issues the loads a bf16 walk does for twice the weights.
auto tCodegenWideInt8PairReads = test("GPU/codegenWideInt8PairReads") = []
{
    auto builder = ShaderBuilder {};

    auto weights = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto i = builder.threadId();

    auto pair = weights.readUInt8x8(i);

    builder.write(output, i * 2u, pair.low);
    builder.write(output, i * 2u + 1u, pair.high);

    const auto& graph = builder.graph();
    auto metal = emitMetal(graph);
    auto hlsl = emitHlsl(graph);
    auto glsl = emitGlsl(graph);

    check(contains(
        metal,
        "float2 t2 = float2(*((device const packed_float2*) (buffer0 + t0)));"));
    check(countOccurrences(metal, "buffer0 + t0") == 1);
    check(!contains(metal, "buffer0["));

    check(contains(metal, "eacpUnpackUInt8x4(as_type<uint>((t2).x))"));
    check(contains(metal, "eacpUnpackUInt8x4(as_type<uint>((t2).y))"));
    check(countOccurrences(metal, "eacpUnpackUInt8x4(") == 3);

    check(contains(hlsl, "float2 t2 = float2(buffer0[t0], buffer0[t0 + 1u]);"));
    check(countOccurrences(hlsl, "buffer0[t0") == 2);
    check(contains(hlsl, "eacpUnpackUInt8x4(asuint((t2).y))"));

    check(contains(glsl, "vec2 t2 = vec2(buffer0[t0], buffer0[t0 + 1u]);"));
    check(countOccurrences(glsl, "buffer0[t0") == 2);
    check(contains(glsl, "eacpUnpackUInt8x4(floatBitsToUint((t2).y))"));
    check(!contains(glsl, "float4"));

    expectGlslCompiles(graph);
};

// Sixteen nibbles are those same eight bytes, so the wide nibble read is the
// wide byte read's load with the nibble helper over it - twice per word, the
// high four being the word shifted down sixteen.
auto tCodegenWideInt4Reads = test("GPU/codegenWideInt4Reads") = []
{
    auto builder = ShaderBuilder {};

    auto weights = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto i = builder.threadId();

    auto quad = weights.readInt4x16(i);

    builder.write(output, i * 4u, quad.a);
    builder.write(output, i * 4u + 1u, quad.b);
    builder.write(output, i * 4u + 2u, quad.c);
    builder.write(output, i * 4u + 3u, quad.d);

    const auto& graph = builder.graph();
    auto metal = emitMetal(graph);
    auto hlsl = emitHlsl(graph);
    auto glsl = emitGlsl(graph);

    check(contains(
        metal,
        "float2 t3 = float2(*((device const packed_float2*) (buffer0 + t2)));"));
    check(countOccurrences(metal, "buffer0 + t2") == 1);
    check(!contains(metal, "buffer0["));

    check(contains(metal, "uint t4 = as_type<uint>((t3).x);"));
    check(contains(metal, "uint t9 = as_type<uint>((t3).y);"));

    check(contains(hlsl, "float2 t3 = float2(buffer0[t2], buffer0[t2 + 1u]);"));
    check(contains(hlsl, "uint t4 = asuint((t3).x);"));
    check(countOccurrences(hlsl, "buffer0[t2") == 2);

    check(contains(glsl, "vec2 t3 = vec2(buffer0[t2], buffer0[t2 + 1u]);"));
    check(contains(glsl, "uint t4 = floatBitsToUint((t3).x);"));
    check(countOccurrences(glsl, "buffer0[t2") == 2);
    check(!contains(glsl, "float4"));

    // Both halves of each word from the one helper, the high half over the
    // shift - so sixteen values cost one load, two reinterpretations and four
    // calls, and the word a pair of calls shares is named once rather than
    // recomputed.
    for (const auto& source: {metal, hlsl, glsl})
    {
        check(countOccurrences(source, "eacpUnpackInt4x4(") == 5);
        check(contains(source, "eacpUnpackInt4x4(t4)"));
        check(contains(source, "eacpUnpackInt4x4((t4 >> 16u))"));
        check(contains(source, "eacpUnpackInt4x4(t9)"));
        check(contains(source, "eacpUnpackInt4x4((t9 >> 16u))"));
        check(contains(source, "float((bits & 0xfu) ^ 0x8u) - 8.0"));
    }

    expectGlslCompiles(graph);
};

// A GLSL sampler2D over a depth image hands back four channels, so the call
// takes .r; on MSL and HLSL the declared type does that instead.
auto tCodegenGlslDepthSample = test("GPU/codegenGlslDepthSample") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto uv = builder.vertexInput<Float2>();
    auto color = builder.texture();
    auto depth = builder.depthTexture();
    auto carried = builder.varying(uv);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(sample(color, carried).xyz(), sample(depth, carried)));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "depth2d<float> texture1 [[texture(1)]]"));
    check(contains(metal, "texture1.sample(sampler1, input.v0)"));
    check(!contains(metal, "texture1.sample(sampler1, input.v0).r"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "Texture2D<float> texture1 : register(t1);"));
    check(contains(hlsl, "texture1.Sample(samplerConfig0, input.v0)"));
    check(!contains(hlsl, "texture1.Sample(samplerConfig0, input.v0).r"));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl,
                   Strings::format("layout(set = 0, binding = {}) uniform "
                                   "sampler2D texture1;",
                                   vulkanTextureBinding(1))));
    check(contains(glsl, "texture(texture1, vary0).r"));
    check(contains(glsl, "texture(texture0, vary0)"));
    check(!contains(glsl, "texture(texture0, vary0).r"));
    check(countOccurrences(glsl, ").r") == 1);

    expectGlslCompiles(builder.graph());
};

// The whole depth plane of an array target: declared as the array type in all
// three dialects and sampled with the layer beside the coordinate, a Float
// layer rounded on Metal the way the other two round the third component.
auto tCodegenDepthArraySample = test("GPU/codegenDepthArraySample") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto uv = builder.vertexInput<Float2>();
    auto layer = builder.uniform<Float>();
    auto index = builder.uniform<Int>();
    auto depth = builder.depthTextureArray();
    auto carried = builder.varying(uv);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(sample(depth, carried, layer),
                            sample(depth, carried, index),
                            sample(depth, carried, 1),
                            1.0f));

    auto metal = emitMetal(builder.graph());
    check(has(metal, "depth2d_array<float> texture0 [[texture(0)]]"));
    check(
        has(metal, "texture0.sample(sampler0, input.v0, uint(rint(uniforms.u0)))"));
    check(has(metal, "texture0.sample(sampler0, input.v0, uint(uniforms.u1))"));
    check(has(metal, "texture0.sample(sampler0, input.v0, uint(1))"));

    auto hlsl = emitHlsl(builder.graph());
    check(has(hlsl, "Texture2DArray<float> texture0 : register(t0);"));
    check(has(hlsl, "SamplerState samplerConfig0 : register(s0);"));
    check(
        has(hlsl, "texture0.Sample(samplerConfig0, float3(input.v0, uniforms.u0))"));
    check(has(
        hlsl,
        "texture0.Sample(samplerConfig0, float3(input.v0, float(uniforms.u1)))"));

    auto glsl = emitGlsl(builder.graph());
    check(has(glsl,
              Strings::format("layout(set = 0, binding = {}) uniform "
                              "sampler2DArray texture0;",
                              vulkanTextureBinding(0))));
    check(has(glsl, "texture(texture0, vec3(vary0, uniforms.u0)).r"));
    check(has(glsl, "texture(texture0, vec3(vary0, float(uniforms.u1))).r"));

    expectGlslCompiles(builder.graph());
};

// The colour array is the same declaration without the depth: four channels
// back, and no .r on GLSL.
auto tCodegenColorArraySample = test("GPU/codegenColorArraySample") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto uv = builder.vertexInput<Float2>();
    auto layer = builder.uniform<Float>();
    auto layers = builder.textureArray(
        TextureSampling {TextureFilter::Linear, TextureAddressMode::Repeat});
    auto carried = builder.varying(uv);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(sample(layers, carried, layer));

    auto metal = emitMetal(builder.graph());
    check(has(metal, "texture2d_array<float> texture0 [[texture(0)]]"));
    check(
        has(metal, "texture0.sample(sampler0, input.v0, uint(rint(uniforms.u0)))"));

    auto hlsl = emitHlsl(builder.graph());
    check(has(hlsl, "Texture2DArray texture0 : register(t0);"));
    check(
        has(hlsl, "texture0.Sample(samplerConfig3, float3(input.v0, uniforms.u0))"));

    auto glsl = emitGlsl(builder.graph());
    check(has(glsl, "uniform sampler2DArray texture0;"));
    check(has(glsl, "texture(texture0, vec3(vary0, uniforms.u0))"));
    check(!has(glsl, ").r"));

    expectGlslCompiles(builder.graph());
};

// A comparison sample is its own call in each dialect, and the declaration it
// needs is the shadow type on GLSL and a SamplerComparisonState on the static
// sampler register the compare configuration owns on HLSL.
auto tCodegenCompareSample = test("GPU/codegenCompareSample") = []
{
    auto builder = ShaderBuilder {};

    const auto shadowSampling = TextureSampling {
        TextureFilter::Linear, TextureAddressMode::Clamp, TextureCompare::LessEqual};
    const auto shadowIndex = Strings::toString(samplingIndex(shadowSampling));

    auto position = builder.vertexInput<Float2>();
    auto uv = builder.vertexInput<Float2>();
    auto reference = builder.uniform<Float>();
    auto cascade = builder.uniform<Int>();
    auto single = builder.depthTexture(shadowSampling);
    auto cascades = builder.depthTextureArray(shadowSampling);
    auto carried = builder.varying(uv);

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(sampleCompare(single, carried, reference),
                            sampleCompare(cascades, carried, cascade, reference),
                            sampleCompare(cascades, carried, 2, reference),
                            1.0f));

    check(shadowIndex == "6");

    auto metal = emitMetal(builder.graph());
    check(has(metal, "depth2d<float> texture0 [[texture(0)]]"));
    check(has(metal, "depth2d_array<float> texture1 [[texture(1)]]"));
    check(has(metal, "texture0.sample_compare(sampler0, input.v0, uniforms.u0)"));
    check(has(metal,
              "texture1.sample_compare(sampler1, input.v0, uint(uniforms.u1), "
              "uniforms.u0)"));
    check(has(metal,
              "texture1.sample_compare(sampler1, input.v0, uint(2), uniforms.u0)"));

    auto hlsl = emitHlsl(builder.graph());
    check(has(hlsl,
              "SamplerComparisonState samplerConfig" + shadowIndex + " : register(s"
                  + shadowIndex + ");"));
    check(!has(hlsl, "SamplerState samplerConfig"));
    check(has(hlsl,
              "texture0.SampleCmpLevelZero(samplerConfig" + shadowIndex
                  + ", input.v0, uniforms.u0)"));
    check(has(hlsl,
              "texture1.SampleCmpLevelZero(samplerConfig" + shadowIndex
                  + ", float3(input.v0, float(uniforms.u1)), uniforms.u0)"));

    auto glsl = emitGlsl(builder.graph());
    check(has(glsl, "uniform sampler2DShadow texture0;"));
    check(has(glsl, "uniform sampler2DArrayShadow texture1;"));
    check(has(glsl, "texture(texture0, vec3(vary0, uniforms.u0))"));
    check(has(glsl,
              "texture(texture1, vec4(vary0, float(uniforms.u1), uniforms.u0))"));
    check(!has(glsl, ").r"));

    expectGlslCompiles(builder.graph());
};

// A compare configuration sits above the four plain ones and below the
// per-bind registers, and it round-trips through samplingConfiguration, which
// is what every backend builds its fixed set from.
auto tCodegenCompareConfigurations = test("GPU/codegenCompareConfigurations") = []
{
    check(samplingConfigurations <= RenderPass::samplerRegisterBase);

    for (auto index = 0; index < samplingConfigurations; ++index)
    {
        const auto sampling = samplingConfiguration(index);

        check(samplingIndex(sampling) == index);
        check((sampling.compare != TextureCompare::None) == (index >= 4));
    }

    check(samplingIndex(TextureSampling {}) == 0);
};

// The stage built-ins: the vertex ids are entry parameters on Metal and HLSL
// and globals on GLSL, declared only by a shader that reads them, and the
// fragment coordinate is the position member except on GLSL - with HLSL's w
// turned into the 1 / w the other two hand over.
auto tCodegenStageBuiltIns = test("GPU/codegenStageBuiltIns") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto carried = builder.varying(builder.vertexId() + builder.instanceId());
    auto at = builder.fragmentCoordinate();

    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(at.xy(), toFloat(carried), at.w()));

    auto metal = emitMetal(builder.graph());
    check(has(metal,
              "vertexMain(VertexIn input [[stage_in]], uint vertexId [[vertex_id]], "
              "uint instanceId [[instance_id]]"));
    check(has(metal, "(vertexId + instanceId)"));
    check(has(metal, "(input.position).xy"));
    check(has(metal, "(input.position).w"));

    auto hlsl = emitHlsl(builder.graph());
    check(
        has(hlsl,
            "VertexOut vertexMain(VertexIn input, uint vertexId : SV_VertexID, uint "
            "instanceId : SV_InstanceID)"));
    check(has(hlsl, "(float4(input.position.xyz, 1.0 / input.position.w)).w"));

    auto glsl = emitGlsl(builder.graph());
    check(has(glsl, "(uint(gl_VertexIndex) + uint(gl_InstanceIndex))"));
    check(has(glsl, "(gl_FragCoord).xy"));
    check(has(glsl, "(gl_FragCoord).w"));

    expectGlslCompiles(builder.graph());

    auto plain = ShaderBuilder {};
    plain.position(float4(plain.vertexInput<Float2>(), 0.0f, 1.0f));
    plain.fragment(float4(plain.constant(1.0f), 0.0f, 0.0f, 1.0f));

    check(!has(emitMetal(plain.graph()), "_id]]"));
    check(!has(emitHlsl(plain.graph()), "SV_VertexID"));
    check(!has(emitHlsl(plain.graph()), "SV_InstanceID"));
};

// Vulkan's NDC has y down; the fix is a negative viewport height in RenderPass,
// a negation here reversing the winding along with the picture.
auto tCodegenGlslKeepsClipPosition = test("GPU/codegenGlslKeepsClipPosition") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto scale = builder.uniform<Float2>();

    builder.position(float4(position * scale, 0.25f, 1.0f));
    builder.fragment(float4(builder.constant(1.0f), 1.0f, 1.0f, 1.0f));

    auto glsl = emitGlsl(builder.graph());

    check(
        contains(glsl, "    gl_Position = vec4((attr0 * uniforms.u0), 0.25, 1.0);"));
    check(countOccurrences(glsl, "gl_Position") == 1);
    check(!contains(glsl, "gl_Position.y"));

    check(contains(emitMetal(builder.graph()),
                   "    output.position = float4((input.a0 * uniforms.u0), 0.25, "
                   "1.0);"));

    expectGlslCompiles(builder.graph());
};

// `input` and `output` are reserved words in GLSL.
auto tCodegenGlslAvoidsReservedWords =
    test("GPU/codegenGlslAvoidsReservedWords") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto uv = builder.vertexInput<Float2>();
    auto image = builder.texture();
    auto data = builder.inputBuffer();
    auto record = builder.uniform<UInt>();
    auto carried = builder.varying(uv);

    builder.position(float4(position, 0.0f, 1.0f));

    auto shade = builder.var(0.0f);
    builder.ifThen(carried.x() > 0.5f, [&] { shade = data[record]; });

    builder.fragment(sample(image, carried) * shade.get());

    auto glsl = emitGlsl(builder.graph());
    check(!contains(glsl, "input"));
    check(!contains(glsl, "output"));

    // attrN and varyN cannot collide with the constant arrays or the locals.
    check(contains(glsl, "in vec2 attr0;"));
    check(contains(glsl, "in vec2 vary0;"));
    check(contains(glsl, "float v0 = 0.0;"));

    auto kernel = ShaderBuilder {};
    auto kernelInput = kernel.inputBuffer();
    auto kernelOutput = kernel.outputBuffer();
    auto gid = kernel.threadId();
    kernel.write(kernelOutput, gid, kernelInput[gid]);

    check(!contains(emitGlsl(kernel.graph()), "input"));
    check(!contains(emitGlsl(kernel.graph()), "output"));

    expectGlslCompiles(builder.graph());
    expectGlslCompiles(kernel.graph());
};

// GLSL overloads each genType builtin per width, so a scalar beside a vector is
// broadcast there. Found by the UI shape shader's length(max(0.f, q)).
auto tCodegenGlslScalarBesideVector = test("GPU/codegenGlslScalarBesideVector") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto width = builder.uniform<Float>();

    builder.position(float4(position, 0.0f, 1.0f));

    auto q = builder.varying(position);
    auto scalar = q.x() + q.y();

    auto outside = length(max(0.0f, q));
    auto floored = min(q, 0.0f);
    auto held = clamp(q, 0.0f, width);
    auto blended = mix(q, floored, scalar);
    auto gated = step(0.0f, q);
    auto ramp = smoothstep(0.0f, width, q);
    auto curved = pow(q, 2.0f);
    auto angle = atan2(q, 1.0f);

    builder.fragment(
        float4(held + blended + gated, ramp.x() + curved.y() + angle.x(), outside));

    auto metal = emitMetal(builder.graph());
    check(contains(metal, "max(0.0, "));
    check(contains(metal, ", 0.0)"));
    check(contains(metal, "clamp("));
    check(!contains(metal, "float2(0.0)"));

    auto hlsl = emitHlsl(builder.graph());
    check(contains(hlsl, "max(0.0, "));
    check(contains(hlsl, ", 0.0)"));
    check(!contains(hlsl, "float2(0.0)"));

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "max(vec2(0.0), "));
    check(contains(glsl, "min(vary0, vec2(0.0))"));
    check(contains(glsl, "vec2(0.0), vec2(uniforms.u0))"));
    check(contains(glsl, "step(vec2(0.0), vary0)"));
    check(contains(glsl, "pow(vary0, vec2(2.0))"));
    check(contains(glsl, "atan(vary0, vec2(1.0))"));
    check(!contains(glsl, "max(0.0, "));
    check(!contains(glsl, ", 0.0)"));

    auto scalarOnly = ShaderBuilder {};
    auto scalarPosition = scalarOnly.vertexInput<Float2>();
    auto carried = scalarOnly.varying(scalarPosition);

    scalarOnly.position(float4(scalarPosition, 0.0f, 1.0f));
    scalarOnly.fragment(
        float4(smoothstep(0.0f, 1.0f, carried.x()), 0.0f, 0.0f, 1.0f));

    check(contains(emitGlsl(scalarOnly.graph()), "smoothstep(0.0, 1.0, "));

    expectGlslCompiles(builder.graph());
    expectGlslCompiles(scalarOnly.graph());
};

// GLSL refuses a scalar on the left of a shift whose right operand is a vector,
// where MSL and HLSL broadcast it themselves, so the emitter writes the
// constructor in.
auto tCodegenGlslScalarLeftShift = test("GPU/codegenGlslScalarLeftShift") = []
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto carried = builder.varying(position);

    builder.position(float4(position, 0.0f, 1.0f));

    auto cell = toInt(carried * 16.0f);
    auto spread = 1 << cell;
    auto folded = 255 >> cell;

    builder.fragment(
        float4(toFloat(spread.x() + folded.y()) * 0.001f, 0.0f, 0.0f, 1.0f));

    for (const auto& source: {emitMetal(builder.graph()), emitHlsl(builder.graph())})
    {
        check(contains(source, "(1 << t0)"));
        check(contains(source, "(255 >> t0)"));
    }

    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "(ivec2(1) << t0)"));
    check(contains(glsl, "(ivec2(255) >> t0)"));
    check(!contains(glsl, "(1 << t0)"));

    expectGlslCompiles(builder.graph());
};

// A literal that six significant digits cannot hold is written with enough to
// read back the same float, while one that fits keeps its short spelling.
auto tCodegenFloatLiteralRoundTrips = test("GPU/codegenFloatLiteralRoundTrips") = []
{
    auto compute = ShaderBuilder {};

    auto output = compute.outputBuffer();
    auto p = compute.threadPosition();

    compute.write(output, p.x, toFloat(p.y) * 1048576.0f + 0.1f);
    compute.write(output, p.y, toFloat(p.x) * 16777215.0f - 0.3f);

    for (const auto& dialect: everyDialect(compute.graph()))
    {
        check(contains(dialect.source, "1048576.0"));
        check(contains(dialect.source, "16777215.0"));
        check(contains(dialect.source, "0.1"));
        check(contains(dialect.source, "0.3"));
        check(!contains(dialect.source, "1.04858e+06"));
        check(!contains(dialect.source, "1.67772e+07"));
        check(!contains(dialect.source, "0.100000"));
    }

    expectGlslCompiles(compute.graph());
};
