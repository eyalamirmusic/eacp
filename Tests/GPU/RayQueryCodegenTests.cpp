#include "CodegenCommon.h"

#include <eacp/GPU/Codegen/ComputeKernel.h>
#include <eacp/GPU/Codegen/RayQuery.h>
#include <eacp/GPU/Codegen/RayQueryFallbackLayout.h>

#include <bit>
#include <initializer_list>
#include <string>

// Inline ray queries (RayQuery.h) as text: the acceleration structure's
// binding in each dialect, the query the closest-hit, the candidate-loop and
// the shadow forms emit, their flags, a fragment stage tracing, the compute
// fallback's lowering (WGSL's only form), ShaderSource::usesRayQueries and the
// CPU executor walking the fallback's records. The
// GLSL is compiled to SPIR-V 1.4 and 1.6 wherever eacp-spirv is built; what
// the queries hit is pinned on a device elsewhere.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace RayQueryCodegenTests
{
namespace
{
struct RayQuerySources
{
    explicit RayQuerySources(const ShaderGraph& graph)
        : metal(emitMetal(graph))
        , hlsl(emitHlsl(graph))
        , glsl(emitGlsl(graph))
        , wgsl(emitWgsl(graph))
    {
    }

    std::string metal;
    std::string hlsl;
    std::string glsl;
    std::string wgsl;
};

// GL_EXT_ray_query needs SPIR-V 1.4, so the 1.3 target the other codegen
// tests compile for is left out.
void expectRayQueryGlslCompiles(
    const ShaderGraph& graph,
    const std::source_location& location = std::source_location::current())
{
#ifdef EACP_HAS_SPIRV
    using Spirv::Stage;
    using Spirv::Target;

    const auto glsl = emitGlsl(graph);
    auto stages = graph.isCompute() ? Vector<Stage> {Stage::Compute}
                                    : Vector<Stage> {Stage::Vertex, Stage::Fragment};

    for (auto stage: stages)
        for (auto target: {Target::vulkan11Spirv14, Target::vulkan13Spirv16})
        {
            const auto result = Spirv::compileGlsl(stage, glsl, target);
            nano::check(result.succeeded(), result.log + "\n---\n" + glsl, location);
        }
#else
    (void) graph;
    (void) location;
#endif
}

bool appearsInOrder(const std::string& source,
                    std::initializer_list<std::string_view> fragments)
{
    auto at = std::string::size_type {0};

    for (auto fragment: fragments)
    {
        at = source.find(fragment, at);

        if (at == std::string::npos)
            return false;

        at += fragment.size();
    }

    return true;
}

// One ray per thread: origins and directions from two buffers, the scene at
// storage slot 2, the result written to slot 3.
struct TraceKernel
{
    TraceKernel()
    {
        origins = builder.inputBuffer();
        directions = builder.inputBuffer();
        scene = builder.accelerationStructure();
        output = builder.outputBuffer();
    }

    RayDescription ray()
    {
        auto id = builder.threadId();
        return {origins.read3(id),
                builder.constant(0.001f),
                directions.read3(id),
                builder.constant(100.f)};
    }

    void write(const Float& value)
    {
        builder.write(output, builder.threadId(), value);
    }

    const ShaderGraph& graph() const { return builder.graph(); }

    ShaderBuilder builder;
    InputBuffer origins;
    InputBuffer directions;
    AccelerationStructure scene;
    OutputBuffer output;
};

struct ClosestHitKernel : TraceKernel
{
    explicit ClosestHitKernel(RayQueryOptions options = {})
    {
        auto hit = traceRay(scene, ray(), 0xffu, options);
        write(select(hit.hit, hit.distance + toFloat(hit.instanceId), -1.f));
    }
};

// The alpha test: a candidate is committed where its first barycentric is
// below a half.
struct CandidateKernel : TraceKernel
{
    explicit CandidateKernel(RayQueryOptions options = {})
    {
        auto test = [](const RayQueryCandidate& candidate) -> Bool
        { return candidate.barycentrics.x() < 0.5f; };

        auto hit = traceRay(scene, ray(), 0xffu, options, test);
        write(hit.distance);
    }
};

struct ShadowKernel : TraceKernel
{
    ShadowKernel()
    {
        auto blocked = traceAnyHit(scene, ray(), 1u);
        write(select(blocked, 0.f, 1.f));
    }
};

// A full-screen pass whose fragment traces a ray from a uniform origin.
struct FragmentTrace
{
    FragmentTrace()
    {
        auto position = builder.vertexInput<Float2>();
        builder.position(float4(position, 0.f, 1.f));

        auto scene = builder.accelerationStructure();
        auto origin = builder.uniform<Float3>();
        auto direction = builder.uniform<Float3>();
        auto mask = builder.uniform<UInt>();

        auto ray = RayDescription {
            origin, builder.constant(0.f), direction, builder.constant(10.f)};
        auto hit = traceRay(scene, ray, mask, {.cullBackFaces = true});

        builder.fragment(
            float4(hit.barycentrics, hit.distance, toFloat(hit.primitiveIndex)));
    }

    ShaderBuilder builder;
};

// The fallback's records (RayQueryFallbackLayout.h) of one triangle at z = 0,
// (-1, -1), (1, -1), (0, 1), in one instance at the identity.
Vector<std::uint32_t> oneTriangleScene(std::uint32_t id, std::uint32_t mask)
{
    using namespace RayQueryFallback;

    auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    auto records = Vector<std::uint32_t> {};

    auto add =
        [&](std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t w)
    {
        for (auto word: {x, y, z, w})
            records.add(word);
    };

    auto addPoint = [&](float x, float y, float z, std::uint32_t w)
    { add(bits(x), bits(y), bits(z), w); };

    // Twelve records: the header, a node, an instance, a node, a triangle.
    add(1u, 1u, 3u, 11u);

    addPoint(-1.f, -1.f, 0.f, leafFlag);
    addPoint(1.f, 1.f, 0.f, endLink);

    addPoint(1.f, 0.f, 0.f, 0u);
    addPoint(0.f, 1.f, 0.f, 0u);
    addPoint(0.f, 0.f, 1.f, 0u);
    add(7u, 9u, id, mask);

    addPoint(-1.f, -1.f, 0.f, leafFlag);
    addPoint(1.f, 1.f, 0.f, endLink);

    addPoint(-1.f, -1.f, 0.f, 0u);
    addPoint(1.f, -1.f, 0.f, 0u);
    addPoint(0.f, 1.f, 0.f, opaqueFlag);
    return records;
}

struct ShadowRayKernel final : ComputeKernel
{
    ShadowRayKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto ray = RayDescription {
            origins.read3(i), nearest, directions.read3(i), farthest};
        write(output, i, select(traceAnyHit(scene, ray, 0xffu), 0.f, 1.f));
    }

    Uniform<InputBuffer> origins;
    Uniform<InputBuffer> directions;
    Uniform<AccelerationStructure> scene;
    Uniform<OutputBuffer> output;
    Uniform<Float> nearest;
    Uniform<Float> farthest;

    EACP_SHADER(origins, directions, scene, output, nearest, farthest)
};
} // namespace

auto tBindings = test("RayQueryCodegen/declaresTheSceneAtItsBufferSlot") = []
{
    auto kernel = ClosestHitKernel {};
    auto sources = RayQuerySources {kernel.graph()};

    checkAll(sources.metal,
             {"#include <metal_raytracing>",
              "using namespace metal::raytracing;",
              "instance_acceleration_structure buffer2 [[buffer(2)]]"});
    checkAll(sources.hlsl,
             {"RaytracingAccelerationStructure buffer2 : register(t2);"});

    const auto glslBinding = Strings::format("layout(set = 0, binding = {}) uniform "
                                             "accelerationStructureEXT buffer2;",
                                             vulkanComputeBufferBinding(2));
    checkAll(
        sources.glsl,
        {"#version 460\n", "#extension GL_EXT_ray_query : require", glslBinding});

    expectRayQueryGlslCompiles(kernel.graph());
};

auto tClosestHit = test("RayQueryCodegen/closestHitForcesOpaque") = []
{
    auto kernel = ClosestHitKernel {};
    auto sources = RayQuerySources {kernel.graph()};

    // Metal names the winding down the ray: clockwise there is
    // counter-clockwise seen from the origin, eacp's front face.
    checkAll(sources.metal,
             {"intersection_query<triangle_data, instancing> rq0;",
              "rq0Params.set_triangle_front_facing_winding(winding::clockwise);",
              "rq0Params.force_opacity(forced_opacity::opaque);",
              "rq0.reset(ray(",
              ", buffer2, 255u, rq0Params);",
              "while (rq0.next())",
              "rq0.get_committed_intersection_type() == "
              "intersection_type::triangle",
              "rq0.get_committed_distance()",
              "rq0.get_committed_user_instance_id()"});
    checkNone(sources.metal,
              {"accept_any_intersection", "set_triangle_cull_mode", "commit_"});

    checkAll(sources.hlsl,
             {"RayQuery<RAY_FLAG_FORCE_OPAQUE> rq0;",
              "RayDesc rq0Ray;",
              "rq0.TraceRayInline(buffer2, RAY_FLAG_NONE, 255u, rq0Ray);",
              "while (rq0.Proceed())",
              "rq0.CommittedStatus() == COMMITTED_TRIANGLE_HIT",
              "rq0.CommittedRayT()",
              "rq0.CommittedInstanceID()"});

    checkAll(sources.glsl,
             {"rayQueryEXT rq0;",
              "rayQueryInitializeEXT(rq0, buffer2, gl_RayFlagsOpaqueEXT, 255u, ",
              "while (rayQueryProceedEXT(rq0))",
              "rayQueryGetIntersectionTypeEXT(rq0, true) == "
              "gl_RayQueryCommittedIntersectionTriangleEXT",
              "rayQueryGetIntersectionTEXT(rq0, true)",
              "uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq0, true))"});

    // The committed hit is read after the traversal, never before it.
    check(appearsInOrder(sources.metal,
                         {"rq0.reset(", "rq0.next()", "get_committed_distance"}));
    check(appearsInOrder(sources.hlsl,
                         {"TraceRayInline", "Proceed()", "CommittedRayT"}));
    check(appearsInOrder(sources.glsl,
                         {"rayQueryInitializeEXT",
                          "rayQueryProceedEXT",
                          "IntersectionTEXT(rq0, true)"}));

    expectRayQueryGlslCompiles(kernel.graph());
};

auto tCandidates = test("RayQueryCodegen/candidateLoopCommitsWhatItAccepts") = []
{
    auto kernel = CandidateKernel {};
    auto sources = RayQuerySources {kernel.graph()};

    // With a candidate test each run keeps its own opacity: opaque runs
    // commit without reaching the test.
    checkAll(sources.metal,
             {"if (rq0.get_candidate_intersection_type() == "
              "intersection_type::triangle)",
              "rq0.get_candidate_triangle_barycentric_coord()",
              "rq0.commit_triangle_intersection();"});
    checkNone(sources.metal, {"force_opacity"});
    check(appearsInOrder(sources.metal,
                         {"while (rq0.next())",
                          "get_candidate_triangle_barycentric_coord",
                          "commit_triangle_intersection",
                          "get_committed_distance"}));

    checkAll(sources.hlsl,
             {"RayQuery<RAY_FLAG_NONE> rq0;",
              "if (rq0.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)",
              "rq0.CandidateTriangleBarycentrics()",
              "rq0.CommitNonOpaqueTriangleHit();"});
    checkNone(sources.hlsl, {"RAY_FLAG_FORCE_"});
    check(appearsInOrder(sources.hlsl,
                         {"Proceed()",
                          "CandidateTriangleBarycentrics",
                          "CommitNonOpaqueTriangleHit",
                          "CommittedRayT"}));

    checkAll(sources.glsl,
             {"rayQueryInitializeEXT(rq0, buffer2, gl_RayFlagsNoneEXT, 255u, ",
              "if (rayQueryGetIntersectionTypeEXT(rq0, false) == "
              "gl_RayQueryCandidateIntersectionTriangleEXT)",
              "rayQueryGetIntersectionBarycentricsEXT(rq0, false)",
              "rayQueryConfirmIntersectionEXT(rq0);"});
    checkNone(sources.glsl, {"gl_RayFlagsOpaqueEXT", "gl_RayFlagsNoOpaqueEXT"});

    // A candidate field the test never reads is never declared.
    checkNone(sources.metal, {"get_candidate_primitive_id"});

    expectRayQueryGlslCompiles(kernel.graph());
};

auto tAcceptFirstHit = test("RayQueryCodegen/shadowRayAcceptsTheFirstHit") = []
{
    auto kernel = ShadowKernel {};
    auto sources = RayQuerySources {kernel.graph()};

    checkAll(sources.metal,
             {"rq0Params.accept_any_intersection(true);",
              "rq0Params.force_opacity(forced_opacity::opaque);",
              ", buffer2, 1u, rq0Params);"});
    checkNone(sources.metal, {"get_committed_distance"});

    checkAll(sources.hlsl,
             {"RayQuery<RAY_FLAG_FORCE_OPAQUE | "
              "RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> rq0;"});
    checkAll(sources.glsl,
             {"gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT"});

    auto options = ClosestHitKernel {{.acceptFirstHit = true}};
    checkAll(emitMetal(options.graph()), {"accept_any_intersection(true)"});

    expectRayQueryGlslCompiles(kernel.graph());
};

auto tCull = test("RayQueryCodegen/cullsBackFacesWhenAsked") = []
{
    auto kernel = CandidateKernel {{.cullBackFaces = true}};
    auto sources = RayQuerySources {kernel.graph()};

    checkAll(sources.metal,
             {"rq0Params.set_triangle_cull_mode(triangle_cull_mode::back);"});
    checkAll(sources.hlsl, {"RayQuery<RAY_FLAG_CULL_BACK_FACING_TRIANGLES> rq0;"});
    checkAll(sources.glsl, {"gl_RayFlagsCullBackFacingTrianglesEXT"});

    expectRayQueryGlslCompiles(kernel.graph());
};

auto tTwoQueries = test("RayQueryCodegen/eachTraceIsAQueryOfItsOwn") = []
{
    auto kernel = TraceKernel {};
    auto first = traceRay(kernel.scene, kernel.ray(), 0xffu);
    auto second = traceAnyHit(kernel.scene, kernel.ray(), 2u);
    kernel.write(select(second, first.distance, 0.f));

    auto sources = RayQuerySources {kernel.graph()};
    checkAll(sources.metal,
             {" rq0;", " rq1;", "rq1Params.accept_any_intersection(true);"});
    check(occurrences(sources.metal, "instance_acceleration_structure") == 1);

    expectRayQueryGlslCompiles(kernel.graph());
};

auto tFragment = test("RayQueryCodegen/fragmentStageTraces") = []
{
    auto shader = FragmentTrace {};
    const auto& graph = shader.builder.graph();
    auto sources = RayQuerySources {graph};

    check(!graph.isCompute());

    const auto metalBinding =
        Strings::format("instance_acceleration_structure buffer0 [[buffer({})]]",
                        RenderPass::bufferBase);
    checkAll(sources.metal,
             {metalBinding,
              "triangle_cull_mode::back",
              "rq0.get_committed_triangle_barycentric_coord()"});
    check(appearsInOrder(sources.metal, {"fragment ", metalBinding, "rq0.reset"}));

    const auto hlslBinding =
        Strings::format("RaytracingAccelerationStructure buffer0 : register(t{});",
                        RenderPass::bufferRegisterBase);
    checkAll(sources.hlsl,
             {hlslBinding,
              "RayQuery<RAY_FLAG_FORCE_OPAQUE | "
              "RAY_FLAG_CULL_BACK_FACING_TRIANGLES>"});

    const auto glslBinding = Strings::format("layout(set = 0, binding = {}) uniform "
                                             "accelerationStructureEXT buffer0;",
                                             vulkanBufferBinding(0));
    checkAll(sources.glsl, {glslBinding});

    // The web builds the fallback's form alone, where the scene is a storage
    // buffer.
    const auto generated = shader.builder.build();
    const auto kind = detail::nativeShaderBackend() == ShaderBackend::WebGPU
                          ? BindingKind::StorageBuffer
                          : BindingKind::AccelerationStructure;
    const auto* binding = generated.reflection.findBinding(kind, 0);
    check(binding != nullptr);

    if (binding != nullptr)
    {
        check(binding->stages.fragment);
        check(!binding->stages.vertex);
        check(!binding->isTextureSlot());
    }

    expectRayQueryGlslCompiles(graph);
};

// WebGPU has no ray queries: its WGSL is the compute fallback's walk, reading
// the scene's records from a storage buffer at the scene's slot.
auto tWgsl = test("RayQueryCodegen/webGpuWalksTheFallback") = []
{
    auto kernel = ClosestHitKernel {};
    auto shader = FragmentTrace {};

    for (const auto* graph: {&kernel.graph(), &shader.builder.graph()})
    {
        auto wgsl = emitWgsl(*graph);
        checkAll(wgsl, {"fn ", "array<u32>", "while ("});
        checkNone(wgsl, {"WebGPU has no ray", "acceleration_structure", "rayQuery"});
        check(wgsl == emitWgsl(graph->withRayQueriesLowered()));
    }

    checkAll(emitWgsl(kernel.graph()), {"@compute", "@binding(2)"});
    checkAll(emitWgsl(shader.builder.graph()), {"@fragment"});

    const auto generated = buildShader(kernel.graph(), ShaderBackend::WebGPU);
    check(!generated.source.usesRayQueries);
    check(generated.rayQueryFallback == nullptr);
    check(generated.reflection.findBinding(BindingKind::StorageBuffer, 2)
          != nullptr);
};

// Every query of every kind lowers to the walk, which no dialect needs ray
// tracing for: the forms a program compiles where the device has no ray
// queries or the fallback is forced. buildShader carries that form beside the
// hardware one.
auto tLowered = test("RayQueryCodegen/everyDialectLowersTheQueries") = []
{
    auto closest = ClosestHitKernel {};
    auto candidates = CandidateKernel {};
    auto culled = CandidateKernel {{.cullBackFaces = true}};
    auto shadow = ShadowKernel {};
    auto fragment = FragmentTrace {};

    auto twice = TraceKernel {};
    auto first = traceRay(twice.scene, twice.ray(), 0xffu);
    auto second = traceAnyHit(twice.scene, twice.ray(), 2u);
    twice.write(select(second, first.distance, 0.f));

    for (const auto* graph: {&closest.graph(),
                             &candidates.graph(),
                             &culled.graph(),
                             &shadow.graph(),
                             &twice.graph(),
                             &fragment.builder.graph()})
    {
        const auto lowered = graph->withRayQueriesLowered();
        check(graph->usesRayQueries());
        check(!lowered.usesRayQueries());

        auto sources = RayQuerySources {lowered};
        checkNone(sources.metal, {"metal_raytracing", "intersection_query"});
        checkNone(sources.hlsl, {"RayQuery<", "RaytracingAccelerationStructure"});
        checkNone(sources.glsl, {"GL_EXT_ray_query", "rayQueryEXT"});

        for (auto backend:
             {ShaderBackend::Metal, ShaderBackend::DirectX, ShaderBackend::Vulkan})
        {
            const auto generated = buildShader(*graph, backend);
            check(generated.source.usesRayQueries);
            check(generated.rayQueryFallback != nullptr);

            if (generated.rayQueryFallback != nullptr)
            {
                const auto& fallback = generated.forRayQueries(true);
                check(!fallback.source.usesRayQueries);
                check(fallback.source.source
                      == buildShader(lowered, backend).source.source);
            }

            check(&generated.forRayQueries(false) == &generated);
        }

        expectRayQueryGlslCompiles(lowered);
    }
};

auto tUsesRayQueries = test("RayQueryCodegen/sourcesSayTheyTrace") = []
{
    auto kernel = ClosestHitKernel {};

    for (auto backend:
         {ShaderBackend::Metal, ShaderBackend::DirectX, ShaderBackend::Vulkan})
    {
        auto generated = buildShader(kernel.graph(), backend);
        check(generated.source.usesRayQueries);
        check(generated.reflection.usesRayQueries);
    }

    auto plain = ShaderBuilder {};
    auto input = plain.inputBuffer();
    auto output = plain.outputBuffer();
    plain.write(output, plain.threadId(), input[plain.threadId()]);

    check(!plain.graph().usesRayQueries());
    check(!buildShader(plain.graph(), ShaderBackend::Metal).source.usesRayQueries);
};

// The CPU executor runs the fallback's walk over records bound at the scene's
// slot: here one triangle, counter-clockwise seen from +z, in one instance
// with id 5 and the given mask.
auto tCpuRuns = test("RayQueryCodegen/cpuExecutorWalksTheFallback") = []
{
    auto closest = ClosestHitKernel {};
    auto shadow = ShadowKernel {};

    auto closestRun = CpuCompute::Executor {closest.graph()};
    auto shadowRun = CpuCompute::Executor {shadow.graph()};
    check(closestRun.isValid(), closestRun.reason());
    check(shadowRun.isValid(), shadowRun.reason());

    auto origins = Vector<float> {0.f, 0.f, 1.f, 5.f, 5.f, 1.f};
    auto directions = Vector<float> {0.f, 0.f, -1.f, 0.f, 0.f, -1.f};

    auto dispatch =
        [&](CpuCompute::Executor& executor, TraceKernel& kernel, std::uint32_t mask)
    {
        auto records = oneTriangleScene(5u, mask);
        auto output = Vector<float> {7.f, 7.f};
        auto bindings = CpuCompute::Bindings {};
        bindings.set(kernel.origins, origins);
        bindings.set(kernel.directions, directions);
        bindings.set(kernel.scene, records);
        bindings.set(kernel.output, output);
        check(executor.dispatch(bindings, 2));
        return output;
    };

    auto hits = dispatch(closestRun, closest, 0xffu);
    check(hits[0] == 1.f + 5.f, std::to_string(hits[0]));
    check(hits[1] == -1.f, std::to_string(hits[1]));

    auto blocked = dispatch(shadowRun, shadow, 1u);
    check(blocked[0] == 0.f && blocked[1] == 1.f);

    auto masked = dispatch(shadowRun, shadow, 2u);
    check(masked[0] == 1.f && masked[1] == 1.f);
};

auto tMember = test("RayQueryCodegen/memberTakesTheNextBufferSlot") = []
{
    auto kernel = ShadowRayKernel {};

    check(kernel.scene.slot == 2);
    check(kernel.output.slot == 3);
    check(kernel.scene.value == nullptr);

    const auto onTheWeb = detail::nativeShaderBackend() == ShaderBackend::WebGPU;
    const auto* binding = kernel.reflection().findBinding("scene");
    check(binding != nullptr);

    if (binding != nullptr)
    {
        check(binding->kind
              == (onTheWeb ? BindingKind::StorageBuffer
                           : BindingKind::AccelerationStructure));
        check(binding->slot == 2);
        check(binding->stages.compute);
    }

    check(kernel.source().usesRayQueries == !onTheWeb);
    checkAll(emitMetal(kernel.graph()),
             {"instance_acceleration_structure buffer2 [[buffer(2)]]",
              "accept_any_intersection(true)"});

    expectRayQueryGlslCompiles(kernel.graph());
};
} // namespace RayQueryCodegenTests
