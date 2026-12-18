#include "Buffers.h"
#include "Common.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <string>

// The Metal acceleration structures under hand-written MSL ray queries: a
// bottom level from an indexed vertex buffer placed twice by a top level, and
// what a closest hit reports (distance, barycentrics, primitive and geometry
// index, instance id, facing); masks, culling and tMax; refits of either level
// moving the hit; a non-opaque run whose candidate loop is the alpha test; and
// a fragment shader that traces. Builds and the pass that traces go on one
// command buffer, so the ordering between them is Metal's hazard tracking.
//
// Self-skips where Device::supportsRayQueries() is false.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace RayQueryMetalTests
{
namespace
{
// flags: the candidate loop runs (rejecting primitive 0, the alpha test),
// accept the first hit, cull back faces, the loop rejects every candidate.
constexpr auto alphaTest = 1u;
constexpr auto acceptFirst = 2u;
constexpr auto cullBack = 4u;
constexpr auto rejectAll = 8u;

constexpr auto rayMaxDistance = 100.f;

struct TestRay
{
    float origin[3];
    float tMin = 0.f;
    float direction[3];
    float tMax = rayMaxDistance;
    std::uint32_t mask = 0xffu;
    std::uint32_t flags = 0;
    std::uint32_t padding[2] = {};
};

struct TestHit
{
    float distance;
    float u;
    float v;
    std::uint32_t primitive;
    std::uint32_t geometry;
    std::uint32_t instance;
    std::uint32_t front;
    std::uint32_t hit;
    std::uint32_t candidates;
};

constexpr auto rayQueryPreamble = R"(
#include <metal_stdlib>
#include <metal_raytracing>
using namespace metal;
using namespace metal::raytracing;

struct TestHit
{
    float distance;
    float u;
    float v;
    uint primitive;
    uint geometry;
    uint instance;
    uint front;
    uint hit;
    uint candidates;
};

TestHit traceOne(instance_acceleration_structure scene,
                 float3 origin, float tMin, float3 direction, float tMax,
                 uint mask, uint flags)
{
    bool loop = (flags & 1u) != 0u;

    // Metal's winding is the mirror of eacp's, as measured by these cases: a
    // triangle counter-clockwise from the ray origin in eacp's right-handed
    // object space is clockwise to Metal, so eacp's front is Metal's default.
    // With a candidate loop, none (not non_opaque) keeps opaque runs out of it.
    intersection_params params;
    params.set_triangle_front_facing_winding(winding::clockwise);
    params.force_opacity(loop ? forced_opacity::none : forced_opacity::opaque);
    params.accept_any_intersection((flags & 2u) != 0u);

    if ((flags & 4u) != 0u)
        params.set_triangle_cull_mode(triangle_cull_mode::back);

    intersection_query<triangle_data, instancing> query;
    query.reset(ray(origin, direction, tMin, tMax), scene, mask, params);

    TestHit result = {};

    while (query.next())
    {
        if (query.get_candidate_intersection_type() == intersection_type::triangle)
        {
            result.candidates += 1u;
            bool accept = (flags & 8u) == 0u
                          && query.get_candidate_primitive_id() != 0u;

            if (accept)
                query.commit_triangle_intersection();
        }
    }

    if (query.get_committed_intersection_type() == intersection_type::triangle)
    {
        float2 barycentrics = query.get_committed_triangle_barycentric_coord();
        result.distance = query.get_committed_distance();
        result.u = barycentrics.x;
        result.v = barycentrics.y;
        result.primitive = query.get_committed_primitive_id();
        result.geometry = query.get_committed_geometry_id();
        result.instance = query.get_committed_user_instance_id();
        result.front = query.is_committed_triangle_front_facing() ? 1u : 0u;
        result.hit = 1u;
    }
    else
    {
        result.distance = tMax;
    }

    return result;
}
)";

constexpr auto traceKernel = R"(
struct TestRay
{
    packed_float3 origin;
    float tMin;
    packed_float3 direction;
    float tMax;
    uint mask;
    uint flags;
    uint2 padding;
};

kernel void traceMain(device const TestRay* rays [[buffer(0)]],
                      instance_acceleration_structure scene [[buffer(1)]],
                      device TestHit* hits [[buffer(2)]],
                      constant uint& count [[buffer(16)]],
                      uint gid [[thread_position_in_grid]])
{
    if (gid >= count)
        return;

    TestRay r = rays[gid];
    hits[gid] = traceOne(scene, float3(r.origin), r.tMin, float3(r.direction),
                         r.tMax, r.mask, r.flags);
}
)";

// The hand-written shaders here trace the API's own structures, which a
// device makes only where the compute fallback is not forced.
bool hasRayQueries()
{
    return Device::shared().supportsRayQueries()
           && !Device::shared().usesRayQueryFallback();
}

ComputePipeline makeTracePipeline()
{
    auto source = ShaderSource::msl(std::string {rayQueryPreamble} + traceKernel);
    source.withCompute("traceMain");
    source.usesRayQueries = true;

    auto library = Device::shared().makeShaderLibrary(source);
    return Device::shared().makeComputePipeline(library);
}

using Recording = std::function<void(CommandBuffer&)>;

// The builds `record` makes, then a pass tracing every ray, on one command
// buffer.
Vector<TestHit> trace(
    const TopLevelAccelerationStructure& scene,
    const Vector<TestRay>& rays,
    const Recording& record = [](CommandBuffer&) {})
{
    auto pipeline = makeTracePipeline();
    check(pipeline.isValid());

    auto count = (int) rays.size();
    auto rayBuffer = storageBufferOf(rays);
    auto hits = outputBuffer<TestHit>(count);
    auto commands = Device::shared().makeCommandBuffer();

    record(commands);

    {
        auto pass = commands.beginCompute();
        pass.setPipeline(pipeline);
        pass.setInputBuffer(rayBuffer, 0);
        pass.setAccelerationStructure(scene, 1);
        pass.setOutputBuffer(hits, 2);
        pass.setUniform((std::uint32_t) count);
        pass.dispatch(count);
    }

    commands.commit();
    return readBack<TestHit>(hits, count);
}

TestRay downward(float x, float y, float z = 5.f)
{
    return {.origin = {x, y, z}, .direction = {0.f, 0.f, -1.f}};
}

TestRay upward(float x, float y, float z = -5.f)
{
    return {.origin = {x, y, z}, .direction = {0.f, 0.f, 1.f}};
}

TestRay withMask(TestRay ray, std::uint32_t mask)
{
    ray.mask = mask;
    return ray;
}

TestRay withFlags(TestRay ray, std::uint32_t flags)
{
    ray.flags = flags;
    return ray;
}

bool near(float value, float expected)
{
    return std::abs(value - expected) < 1.0e-4f;
}

bool isHit(const TestHit& hit,
           float distance,
           std::uint32_t instance,
           std::uint32_t primitive,
           bool front)
{
    return hit.hit == 1u && near(hit.distance, distance) && hit.instance == instance
           && hit.primitive == primitive && hit.front == (front ? 1u : 0u);
}

bool isMiss(const TestHit& hit)
{
    return hit.hit == 0u && hit.distance == rayMaxDistance;
}

// The square [-1, 1]^2 at z = 0 as two triangles, both counter-clockwise seen
// from +z, in a vertex buffer whose position is followed by a padding float.
struct PaddedVertex
{
    float position[3];
    float padding = 0.f;
};

const PaddedVertex squareVertices[] = {
    {{-1.f, -1.f, 0.f}},
    {{1.f, -1.f, 0.f}},
    {{-1.f, 1.f, 0.f}},
    {{1.f, 1.f, 0.f}},
};

const std::uint16_t squareIndices[] = {0, 1, 2, 1, 3, 2};

RayTracingTriangles squareRun(const Buffer& vertices, const Buffer& indices)
{
    return {.vertices = BufferRange::of(vertices),
            .vertexCount = 4,
            .vertexStride = sizeof(PaddedVertex),
            .indices = BufferRange::of(indices),
            .indexCount = 6,
            .indexFormat = IndexFormat::UInt16};
}

constexpr auto leftId = 7u;
constexpr auto rightId = 0x123456u;

// The left instance at x = -3, mask 1; the right one doubled in size at
// (3, 0, -2), mask 2.
Maths::Mat4 leftPlacement()
{
    return Maths::Mat4::translation({-3.f, 0.f, 0.f});
}

Maths::Mat4 rightPlacement()
{
    return Maths::Mat4::translation({3.f, 0.f, -2.f}) * Maths::Mat4::scale(2.f);
}
} // namespace

namespace
{
// A virtual machine's GPU (GitHub's macOS runners) has no ray tracing.
bool isParavirtual(const Device& device)
{
    return device.name().find("Paravirtual") != std::string::npos;
}
} // namespace

auto tSupported = test("RayQueryMetal/deviceAnswersSupport") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    check(device.supportsRayQueries() || device.usesRayQueryFallback());

    // Every Apple-silicon GPU this suite runs on outside a VM has ray tracing.
    if (!isParavirtual(device))
        check(device.supportsRayQueries());
};

auto tInvalidGeometry = test("RayQueryMetal/invalidGeometryMakesNoStructure") = []
{
    if (!hasRayQueries())
        return;

    auto vertices = Device::shared().makeBuffer(squareVertices);
    auto tooShort = RayTracingTriangles {.vertices = BufferRange::of(vertices),
                                         .vertexCount = 40};
    auto bottom = BottomLevelAccelerationStructure {Device::shared(), {tooShort}};
    auto top = TopLevelAccelerationStructure {Device::shared(), 0};

    check(!bottom.isValid());
    check(!top.isValid());
};

auto tClosestHit = test("RayQueryMetal/closestHitReportsTheTriangle") = []
{
    if (!hasRayQueries())
        return;

    auto& device = Device::shared();
    auto vertices = device.makeBuffer(squareVertices);
    auto indices = device.makeBuffer(squareIndices, BufferUsage::Index);
    auto square =
        BottomLevelAccelerationStructure {device, {squareRun(vertices, indices)}};
    auto scene = TopLevelAccelerationStructure {device, 4};

    check(square.isValid() && scene.isValid() && scene.capacity() == 4);

    const AccelerationStructureInstance instances[] = {
        {.transform = leftPlacement(),
         .geometry = &square,
         .id = leftId,
         .mask = 1u},
        {.transform = rightPlacement(),
         .geometry = &square,
         .id = rightId,
         .mask = 2u},
    };

    auto halfSpeed = downward(2.f, -1.f);
    halfSpeed.direction[2] = -2.f;

    auto rays = Vector<TestRay> {
        downward(-3.5f, -0.5f),
        upward(-2.5f, 0.5f),
        halfSpeed,
        withMask(downward(-3.5f, -0.5f), 2u),
        withMask(downward(2.f, -1.f), 2u),
        downward(0.f, 0.f),
        withFlags(upward(-2.5f, 0.5f), cullBack),
        withFlags(downward(-3.5f, -0.5f), cullBack),
    };

    auto shortRay = downward(-3.5f, -0.5f);
    shortRay.tMax = 4.f;

    auto hits = trace(scene,
                      rays,
                      [&](CommandBuffer& commands)
                      {
                          commands.build(square);
                          commands.build(scene, instances);
                      });

    check(square.isBuilt() && scene.isBuilt() && scene.size() == 2);
    check(scene.referencedStructures().size() == 1);

    check(isHit(hits[0], 5.f, leftId, 0, true));
    check(near(hits[0].u, 0.25f) && near(hits[0].v, 0.25f));
    check(hits[0].geometry == 0u);

    check(isHit(hits[1], 5.f, leftId, 1, false));
    check(near(hits[1].u, 0.5f) && near(hits[1].v, 0.25f));

    // Seven units away along a direction two long.
    check(isHit(hits[2], 3.5f, rightId, 0, true));
    check(near(hits[2].u, 0.25f) && near(hits[2].v, 0.25f));

    check(isMiss(hits[3]));
    check(isHit(hits[4], 7.f, rightId, 0, true));
    check(isMiss(hits[5]));
    check(isMiss(hits[6]));
    check(isHit(hits[7], 5.f, leftId, 0, true));

    auto shortHits = trace(scene, {shortRay});
    check(shortHits[0].hit == 0u && near(shortHits[0].distance, 4.f));
};

auto tEmptyScene = test("RayQueryMetal/emptySceneMissesEverything") = []
{
    if (!hasRayQueries())
        return;

    auto scene = TopLevelAccelerationStructure {Device::shared(), 2};
    auto hits = trace(scene,
                      {downward(0.f, 0.f)},
                      [&](CommandBuffer& commands) { commands.build(scene, {}); });

    check(scene.isBuilt() && scene.size() == 0);
    check(isMiss(hits[0]));
};

auto tRefits = test("RayQueryMetal/refitsMoveTheHit") = []
{
    if (!hasRayQueries())
        return;

    auto& device = Device::shared();
    auto vertices = device.makeBuffer(squareVertices);
    auto indices = device.makeBuffer(squareIndices, BufferUsage::Index);
    auto square =
        BottomLevelAccelerationStructure {device,
                                          {squareRun(vertices, indices)},
                                          AccelerationStructureUsage::Refittable};
    auto scene = TopLevelAccelerationStructure {
        device, 2, AccelerationStructureUsage::Refittable};

    AccelerationStructureInstance instances[] = {
        {.transform = leftPlacement(), .geometry = &square, .id = leftId},
        {.transform = rightPlacement(), .geometry = &square, .id = rightId},
    };

    auto rays = Vector<TestRay> {
        downward(-3.5f, -0.5f), downward(-13.5f, -0.5f), downward(2.f, -1.f)};

    auto before = trace(scene,
                        rays,
                        [&](CommandBuffer& commands)
                        {
                            commands.build(square);
                            commands.build(scene, instances);
                        });

    check(isHit(before[0], 5.f, leftId, 0, true));
    check(isMiss(before[1]));
    check(isHit(before[2], 7.f, rightId, 0, true));

    // The square one unit further down in object space, and the left instance
    // ten units further left.
    PaddedVertex lowered[4];

    for (auto index = 0; index < 4; ++index)
    {
        lowered[index] = squareVertices[index];
        lowered[index].position[2] = -1.f;
    }

    vertices.update(lowered, sizeof(lowered));
    instances[0].transform = Maths::Mat4::translation({-13.f, 0.f, 0.f});

    auto after = trace(scene,
                       rays,
                       [&](CommandBuffer& commands)
                       {
                           commands.refit(square);
                           commands.refit(scene, instances);
                       });

    check(isMiss(after[0]));
    check(isHit(after[1], 6.f, leftId, 0, true));
    check(isHit(after[2], 9.f, rightId, 0, true));
};

// Builds submitted back to back without waiting, each placing the instance
// somewhere else: every one must trace its own instances, not bytes a later
// build wrote while it was still queued.
auto tInFlightBuilds = test("RayQueryMetal/queuedBuildsKeepTheirOwnInstances") = []
{
    if (!hasRayQueries())
        return;

    constexpr auto frames = 6;

    auto& device = Device::shared();
    auto vertices = device.makeBuffer(squareVertices);
    auto indices = device.makeBuffer(squareIndices, BufferUsage::Index);
    auto square =
        BottomLevelAccelerationStructure {device, {squareRun(vertices, indices)}};
    auto scene = TopLevelAccelerationStructure {device, 1};
    auto pipeline = makeTracePipeline();

    auto setup = device.makeCommandBuffer();
    setup.build(square);
    setup.commit();

    auto rayBuffers = Vector<Buffer> {};
    auto hitBuffers = Vector<Buffer> {};
    auto submitted = OwnedVector<CommandBuffer> {};

    for (auto frame = 0; frame < frames; ++frame)
    {
        auto x = -10.f * (float) frame;
        const AccelerationStructureInstance instances[] = {
            {.transform = Maths::Mat4::translation({x, 0.f, 0.f}),
             .geometry = &square,
             .id = (std::uint32_t) frame}};

        rayBuffers.add(storageBufferOf(Vector<TestRay> {downward(x - 0.5f, -0.5f)}));
        hitBuffers.add(outputBuffer<TestHit>(1));

        auto& commands = submitted.createNew(device);
        commands.build(scene, instances);

        {
            auto pass = commands.beginCompute();
            pass.setPipeline(pipeline);
            pass.setInputBuffer(rayBuffers.back(), 0);
            pass.setAccelerationStructure(scene, 1);
            pass.setOutputBuffer(hitBuffers.back(), 2);
            pass.setUniform(1u);
            pass.dispatch(1);
        }

        commands.submit();
    }

    for (auto& commands: submitted)
        commands->wait();

    for (auto frame = 0; frame < frames; ++frame)
    {
        auto hit = readBack<TestHit>(hitBuffers[frame], 1)[0];
        check(isHit(hit, 5.f, (std::uint32_t) frame, 0, true));
    }
};

auto tAlphaTest = test("RayQueryMetal/candidateLoopIsTheAlphaTest") = []
{
    if (!hasRayQueries())
        return;

    // One buffer, two runs: a non-opaque pair of triangles at z = 0 and
    // z = -1, then an opaque one at z = -2, all over the same square corner.
    const float positions[] = {
        -1.f, -1.f, 0.f,  1.f, -1.f, 0.f,  -1.f, 1.f, 0.f,
        -1.f, -1.f, -1.f, 1.f, -1.f, -1.f, -1.f, 1.f, -1.f,
        -1.f, -1.f, -2.f, 1.f, -1.f, -2.f, -1.f, 1.f, -2.f,
    };

    auto& device = Device::shared();
    auto vertices = device.makeBuffer(positions);
    auto layered = BottomLevelAccelerationStructure {
        device,
        {{.vertices = {&vertices, 0, 18 * sizeof(float)},
          .vertexCount = 6,
          .opaque = false},
         {.vertices = {&vertices, 18 * sizeof(float), 9 * sizeof(float)},
          .vertexCount = 3}}};
    auto scene = TopLevelAccelerationStructure {device, 1};

    const AccelerationStructureInstance instances[] = {
        {.geometry = &layered, .id = 3u}};

    auto rays = Vector<TestRay> {
        downward(-0.5f, -0.5f),
        withFlags(downward(-0.5f, -0.5f), alphaTest),
        withFlags(downward(-0.5f, -0.5f), alphaTest | rejectAll),
        withFlags(downward(-0.5f, -0.5f), acceptFirst),
        withFlags(downward(-0.5f, -0.5f), alphaTest | acceptFirst),
    };

    auto hits = trace(scene,
                      rays,
                      [&](CommandBuffer& commands)
                      {
                          commands.build(layered);
                          commands.build(scene, instances);
                      });

    // Without a loop everything is opaque: the nearest triangle.
    check(isHit(hits[0], 5.f, 3u, 0, true));
    check(hits[0].geometry == 0u && hits[0].candidates == 0u);

    // The loop sees the two non-opaque triangles, never the opaque one.
    check(isHit(hits[1], 6.f, 3u, 1, true));
    check(hits[1].geometry == 0u && hits[1].candidates == 2u);

    check(isHit(hits[2], 7.f, 3u, 0, true));
    check(hits[2].geometry == 1u && hits[2].candidates == 2u);

    check(hits[3].hit == 1u);
    check(near(hits[3].distance, 5.f) || near(hits[3].distance, 6.f)
          || near(hits[3].distance, 7.f));

    check(hits[4].hit == 1u);
    check(near(hits[4].distance, 6.f) || near(hits[4].distance, 7.f));
};

auto tFragmentTraces = test("RayQueryMetal/fragmentShaderTraces") = []
{
    if (!hasRayQueries())
        return;

    constexpr auto fragmentSource = R"(
struct VertexIn
{
    float2 position [[attribute(0)]];
};

struct VertexOut
{
    float4 position [[position]];
};

vertex VertexOut vertexMain(VertexIn in [[stage_in]])
{
    VertexOut out;
    out.position = float4(in.position, 0.0, 1.0);
    return out;
}

// The left half traces at the left instance; the right half at nothing.
fragment float4 fragmentMain(VertexOut in [[stage_in]],
                             instance_acceleration_structure scene [[buffer(24)]])
{
    float x = in.position.x < 2.0 ? -3.5 : 0.0;
    TestHit hit = traceOne(scene, float3(x, -0.5, 5.0), 0.0,
                           float3(0.0, 0.0, -1.0), 100.0, 0xffu, 0u);

    return float4(float(hit.hit), float(hit.instance) / 255.0,
                  float(hit.primitive) / 255.0, 1.0);
}
)";

    auto& device = Device::shared();
    auto source = ShaderSource::msl(std::string {rayQueryPreamble} + fragmentSource);
    source.withVertex("vertexMain").withFragment("fragmentMain");
    source.usesRayQueries = true;

    auto library = device.makeShaderLibrary(source);
    auto quad = device.makeBuffer(fullQuad, sizeof(fullQuad));
    auto target = device.makeTexture({.width = 4,
                                      .height = 4,
                                      .format = TextureFormat::RGBA8Unorm,
                                      .renderTarget = true});

    auto pipelineDescriptor = RenderPipelineDescriptor {
        .library = &library,
        .colorFormat = pixelFormatFor(TextureFormat::RGBA8Unorm)};
    pipelineDescriptor.vertexLayout.attribute(VertexFormat::Float2, 0);
    pipelineDescriptor.vertexLayout.stride = sizeof(QuadVertex);
    auto pipeline = device.makeRenderPipeline(pipelineDescriptor);

    check(target.isValid() && pipeline.isValid());

    auto vertices = device.makeBuffer(squareVertices);
    auto indices = device.makeBuffer(squareIndices, BufferUsage::Index);
    auto square =
        BottomLevelAccelerationStructure {device, {squareRun(vertices, indices)}};
    auto scene = TopLevelAccelerationStructure {device, 1};

    const AccelerationStructureInstance instances[] = {
        {.transform = leftPlacement(), .geometry = &square, .id = leftId}};

    runFrame(
        [&](Frame& frame)
        {
            frame.build(square);
            frame.build(scene, instances);

            auto pass = frame.beginPass(target, {Graphics::Color::black()});
            pass.setPipeline(pipeline);
            pass.setFragmentAccelerationStructure(scene, 0);
            pass.setVertexBuffer(quad);
            pass.draw(6);
        });

    auto texels = Vector<std::uint8_t> {};
    texels.resize(4 * 4 * 4);
    target.read(texels.data());

    for (auto y = 0; y < 4; ++y)
    {
        for (auto x = 0; x < 4; ++x)
        {
            const auto* texel = texels.data() + (y * 4 + x) * 4;
            auto left = x < 2;

            check(texel[0] == (left ? 255 : 0));
            check(texel[1] == (left ? leftId : 0));
            check(texel[2] == 0);
            check(texel[3] == 255);
        }
    }
};
} // namespace RayQueryMetalTests
