#include <eacp/TestSupport/Pixels.h>
#include "Common.h"
#include "DxcCommon.h"

#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/GPU/Dxc/DxcResource.h>
#include <eacp/GPU/Shader/PrecompiledD3D12.h>
#include <eacp/GPU/ShaderCompiler/Backends.h>

#include <cmath>
#include <cstdint>
#include <optional>

// The D3D12 half of hardware ray queries, driven through hand-written HLSL:
// the structures DXR builds from eacp's buffers, traced by inline RayQuery
// objects in a kernel and in a pixel shader, and what a hit reports - distance,
// barycentrics, primitive, geometry and instance, and which face. A source that
// traces rays compiles only through DXC at Shader Model 6.5, so each case that
// traces enables it (the build's precompile DXC where there is one, the online
// release otherwise) and puts the options back. Self-skips without a device
// that has ray queries, and where DXC does not load.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace RayQueryD3D12Tests
{
namespace
{
struct RayRecord
{
    float origin[3];
    float tMin = 0.f;
    float direction[3];
    float tMax = 100.f;
    std::uint32_t mask = 0xffu;
    std::uint32_t mode = 0;
    std::uint32_t accept = 0;
    std::uint32_t unused = 0;
};

struct HitRecord
{
    std::uint32_t hit = 0;
    float distance = 0.f;
    float barycentrics[2] = {};
    std::uint32_t primitiveIndex = 0;
    std::uint32_t geometryIndex = 0;
    std::uint32_t instanceId = 0;
    std::uint32_t frontFace = 0;
    std::uint32_t candidates = 0;
    std::uint32_t opaqueCandidates = 0;
    std::uint32_t unused[2] = {};
};

static_assert(sizeof(RayRecord) == 48 && sizeof(HitRecord) == 48);

enum Mode : std::uint32_t
{
    closest = 0,
    acceptFirst = 1,
    candidateLoop = 2,
    cullBackFaces = 3
};

// One ray per thread, its query picked by the ray's mode. The candidate loop
// commits a non-opaque candidate whose primitive index is a set bit of the
// ray's accept mask, and counts what it saw.
constexpr auto traceKernel = R"(
struct Ray
{
    float3 origin;
    float tMin;
    float3 direction;
    float tMax;
    uint mask;
    uint mode;
    uint accept;
    uint unused;
};

struct Hit
{
    uint hit;
    float distance;
    float2 barycentrics;
    uint primitiveIndex;
    uint geometryIndex;
    uint instanceId;
    uint frontFace;
    uint candidates;
    uint opaqueCandidates;
    uint2 unused;
};

cbuffer Params : register(b0) { uint rayCount; };

RaytracingAccelerationStructure scene : register(t0);
StructuredBuffer<Ray> rays : register(t1);
RWStructuredBuffer<Hit> hits : register(u2);

#define READ_COMMITTED(query, result)                                        \
    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT)                   \
    {                                                                        \
        result.hit = 1;                                                      \
        result.distance = query.CommittedRayT();                             \
        result.barycentrics = query.CommittedTriangleBarycentrics();         \
        result.primitiveIndex = query.CommittedPrimitiveIndex();             \
        result.geometryIndex = query.CommittedGeometryIndex();               \
        result.instanceId = query.CommittedInstanceID();                     \
        result.frontFace = query.CommittedTriangleFrontFace() ? 1 : 0;       \
    }

[numthreads(64, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= rayCount)
        return;

    Ray ray = rays[id.x];

    RayDesc desc;
    desc.Origin = ray.origin;
    desc.TMin = ray.tMin;
    desc.Direction = ray.direction;
    desc.TMax = ray.tMax;

    Hit result = (Hit) 0;
    result.distance = ray.tMax;

    if (ray.mode == 0)
    {
        RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
        query.TraceRayInline(scene, RAY_FLAG_NONE, ray.mask, desc);
        query.Proceed();
        READ_COMMITTED(query, result)
    }
    else if (ray.mode == 1)
    {
        RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
        query.TraceRayInline(scene, RAY_FLAG_NONE, ray.mask, desc);
        query.Proceed();
        READ_COMMITTED(query, result)
    }
    else if (ray.mode == 2)
    {
        RayQuery<RAY_FLAG_NONE> query;
        query.TraceRayInline(scene, RAY_FLAG_NONE, ray.mask, desc);

        while (query.Proceed())
        {
            if (query.CandidateType() != CANDIDATE_NON_OPAQUE_TRIANGLE)
                continue;

            result.candidates += 1;

            if (query.CandidateGeometryIndex() != 0)
                result.opaqueCandidates += 1;

            if ((ray.accept >> query.CandidatePrimitiveIndex()) & 1)
                query.CommitNonOpaqueTriangleHit();
        }

        READ_COMMITTED(query, result)
    }
    else
    {
        RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_CULL_BACK_FACING_TRIANGLES> query;
        query.TraceRayInline(scene, RAY_FLAG_NONE, ray.mask, desc);
        query.Proceed();
        READ_COMMITTED(query, result)
    }

    hits[id.x] = result;
}
)";

// Each pixel of a 40x40 target traces down -z from (x, y) in [-0.5, 1.5], so
// the unit quad of instance 7 covers the middle 20x20 pixels. The structure is
// at the first storage-buffer slot of the render signature, t16.
constexpr auto tracePixelShader = R"(
RaytracingAccelerationStructure scene : register(t16);

struct VertexIn { float2 position : TEXCOORD0; };
struct VertexOut { float4 position : SV_Position; };

VertexOut vertexMain(VertexIn input)
{
    VertexOut o;
    o.position = float4(input.position, 0.0, 1.0);
    return o;
}

float4 fragmentMain(VertexOut input) : SV_Target
{
    RayDesc desc;
    desc.Origin = float3(input.position.xy / 40.0 * 2.0 - 0.5, 0.0);
    desc.TMin = 0.0;
    desc.Direction = float3(0.0, 0.0, -1.0);
    desc.TMax = 100.0;

    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(scene, RAY_FLAG_NONE, 0xff, desc);
    query.Proceed();

    if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
        return float4(1.0, 0.0, 0.0, 1.0);

    if (query.CommittedInstanceID() == 7)
        return float4(0.0, 1.0, 0.0, 1.0);

    return float4(0.0, 0.0, 1.0, 1.0);
}
)";

ShaderSource traceSource()
{
    auto source = ShaderSource::hlsl(traceKernel);
    source.withCompute("computeMain");
    source.usesRayQueries = true;
    source.name = "RayQueryD3D12Tests trace kernel";
    return source;
}

ShaderSource pixelTraceSource()
{
    auto source = ShaderSource::hlsl(tracePixelShader);
    source.withVertex("vertexMain").withFragment("fragmentMain");
    source.usesRayQueries = true;
    source.name = "RayQueryD3D12Tests pixel tracer";
    return source;
}

// The hand-written shaders here trace the API's own structures, which a
// device makes only where the compute fallback is not forced, and only once
// DXC is loaded (enableDxc).
bool hasRayQueries()
{
    return Device::shared().isValid() && Device::shared().supportsRayQueries()
           && !Device::shared().isRayQueryFallbackForced();
}

// Leaves DXC as a suite run under EACP_D3D12_DXC=1 loaded it, or loads the
// build's precompile DXC, or the online release.
bool enableDxc()
{
    if (Dxc::status().state == Dxc::State::loaded)
        return true;

    if (const auto directory = testDxcDirectory())
        Dxc::setOptions(
            {.enabled = true, .locateLibrary = [directory] { return *directory; }});
    else
        Dxc::enableFromOnlineResource();

    const auto status = Dxc::load();

    if (status.state != Dxc::State::loaded)
        LOG("RayQueryD3D12: skipped, DXC did not load: ", status.error);

    return status.state == Dxc::State::loaded;
}

// The unit quad in the xy plane, counter-clockwise seen from +z, as two
// indexed triangles: 0 is (0,0) (1,0) (1,1), 1 is (0,0) (1,1) (0,1). Each
// position is followed by three floats a position-first vertex carries, so
// the run's stride is not the packed one.
constexpr float quadVertices[] = {
    0.f, 0.f, 0.f, 9.f, 9.f, 9.f, //
    1.f, 0.f, 0.f, 9.f, 9.f, 9.f, //
    1.f, 1.f, 0.f, 9.f, 9.f, 9.f, //
    0.f, 1.f, 0.f, 9.f, 9.f, 9.f, //
};

constexpr std::uint32_t quadIndices[] = {0, 1, 2, 0, 2, 3};

// Three non-opaque triangles stacked down z (0, -1, -2), unindexed, and one
// opaque one behind them (-3), indexed with 16 bits, all covering x and y in
// [-1, 1].
constexpr float stackVertices[] = {
    -1.f, -1.f, 0.f,  3.f, -1.f, 0.f,  -1.f, 3.f, 0.f, //
    -1.f, -1.f, -1.f, 3.f, -1.f, -1.f, -1.f, 3.f, -1.f, //
    -1.f, -1.f, -2.f, 3.f, -1.f, -2.f, -1.f, 3.f, -2.f, //
};

constexpr float backstopVertices[] = {
    -1.f,
    -1.f,
    -3.f,
    3.f,
    -1.f,
    -3.f,
    -1.f,
    3.f,
    -3.f, //
};

constexpr std::uint16_t backstopIndices[] = {0, 1, 2};

Maths::Mat4 placedAt(float x, float y, float z, float scale = 1.f)
{
    auto transform = Maths::Mat4::scale(scale);
    transform.at(3, 0) = x;
    transform.at(3, 1) = y;
    transform.at(3, 2) = z;
    return transform;
}

RayRecord downFrom(float x, float y, std::uint32_t mask = 0xffu)
{
    auto ray = RayRecord {};
    ray.origin[0] = x;
    ray.origin[1] = y;
    ray.origin[2] = 0.f;
    ray.direction[0] = 0.f;
    ray.direction[1] = 0.f;
    ray.direction[2] = -1.f;
    ray.mask = mask;
    return ray;
}

RayRecord upFrom(float x, float y, float z)
{
    auto ray = downFrom(x, y);
    ray.origin[2] = z;
    ray.direction[2] = 1.f;
    return ray;
}

RayRecord withMode(RayRecord ray, Mode mode, std::uint32_t accept = 0)
{
    ray.mode = mode;
    ray.accept = accept;
    return ray;
}

bool isCloseTo(float value, float expected)
{
    return std::abs(value - expected) < 1e-4f;
}

struct Quad
{
    explicit Quad(
        AccelerationStructureUsage usage = AccelerationStructureUsage::Static)
        : vertices(Device::shared().makeBuffer(quadVertices))
        , indices(Device::shared().makeBuffer(quadIndices, BufferUsage::Index))
        , structure(Device::shared(),
                    {{.vertices = BufferRange::of(vertices),
                      .vertexCount = 4,
                      .vertexStride = 6 * sizeof(float),
                      .indices = BufferRange::of(indices),
                      .indexCount = 6,
                      .indexFormat = IndexFormat::UInt32}},
                    usage)
    {
    }

    Buffer vertices;
    Buffer indices;
    BottomLevelAccelerationStructure structure;
};

struct Stack
{
    Stack()
        : vertices(Device::shared().makeBuffer(stackVertices))
        , backstop(Device::shared().makeBuffer(backstopVertices))
        , backstopIndexBuffer(
              Device::shared().makeBuffer(backstopIndices, BufferUsage::Index))
        , structure(Device::shared(),
                    {{.vertices = BufferRange::of(vertices),
                      .vertexCount = 9,
                      .opaque = false},
                     {.vertices = BufferRange::of(backstop),
                      .vertexCount = 3,
                      .indices = BufferRange::of(backstopIndexBuffer),
                      .indexCount = 3,
                      .indexFormat = IndexFormat::UInt16}})
    {
    }

    Buffer vertices;
    Buffer backstop;
    Buffer backstopIndexBuffer;
    BottomLevelAccelerationStructure structure;
};

struct Tracer
{
    Tracer()
        : library(Device::shared().makeShaderLibrary(traceSource()))
        , pipeline(Device::shared().makeComputePipeline(library))
    {
    }

    bool isValid() const { return library.isValid() && pipeline.isValid(); }

    // Records the trace after whatever `commands` already holds, commits, and
    // reads the hits back.
    Vector<HitRecord> trace(CommandBuffer& commands,
                            const TopLevelAccelerationStructure& scene,
                            const Vector<RayRecord>& rays) const
    {
        auto& device = Device::shared();
        auto rayBuffer = device.makeBuffer(rays, BufferUsage::Storage);
        auto hitBuffer =
            device.makeBuffer((std::int64_t) (rays.size() * sizeof(HitRecord)));
        const auto count = (std::uint32_t) rays.size();

        {
            auto pass = commands.beginCompute();
            pass.setPipeline(pipeline);
            pass.setAccelerationStructure(scene, 0);
            pass.setInputBuffer(rayBuffer, 1);
            pass.setOutputBuffer(hitBuffer, 2);
            pass.setBytes(&count, sizeof(count), 0);
            pass.dispatch((int) count);
        }

        commands.commit();

        auto hits = Vector<HitRecord> {};
        hits.resize(rays.size(), HitRecord {});
        hitBuffer.read(hits.data(), hitBuffer.size());
        return hits;
    }

    ShaderLibrary library;
    ComputePipeline pipeline;
};

// What every tracing case needs before it starts: a device with ray queries,
// DXC, and the kernel compiled through it.
struct Fixture
{
    bool isReady()
    {
        if (!hasRayQueries() || !enableDxc())
            return false;

        tracer.emplace();
        check(tracer->isValid(), tracer->library.compilationInfo().describe());
        return tracer->isValid();
    }

    RestoreDxcOptions restore;
    std::optional<Tracer> tracer;
};

void checkHit(const HitRecord& hit,
              std::uint32_t instance,
              float distance,
              std::uint32_t primitive,
              float u,
              float v,
              bool front = true,
              std::uint32_t geometry = 0)
{
    check(hit.hit == 1);
    check(hit.instanceId == instance, Strings::concat("instance ", hit.instanceId));
    check(isCloseTo(hit.distance, distance),
          Strings::concat("distance ", hit.distance));
    check(hit.primitiveIndex == primitive,
          Strings::concat("primitive ", hit.primitiveIndex));
    check(hit.geometryIndex == geometry,
          Strings::concat("geometry ", hit.geometryIndex));
    check(isCloseTo(hit.barycentrics[0], u) && isCloseTo(hit.barycentrics[1], v),
          Strings::concat(
              "barycentrics ", hit.barycentrics[0], ", ", hit.barycentrics[1]));
    check(hit.frontFace == (front ? 1u : 0u),
          Strings::concat("front face ", hit.frontFace));
}

void checkMiss(const HitRecord& hit, float tMax = 100.f)
{
    check(hit.hit == 0);
    check(isCloseTo(hit.distance, tMax));
}
} // namespace

auto tReportsSupport = test("RayQueryD3D12/supportIsReportedForTheAdapter") = []
{
    if (!Device::shared().isValid())
        return;

    LOG("RayQueryD3D12: ",
        Device::shared().name(),
        Device::shared().supportsRayQueries() ? " has" : " has no",
        " ray queries");
};

auto tRefusesWithoutDxc =
    test("RayQueryD3D12/aTracingSourceWithoutDxcIsInvalidAndSaysWhy") = []
{
    if (!Device::shared().isValid())
        return;

    auto restore = RestoreDxcOptions {};
    Dxc::setOptions({});

    auto library = ShaderLibrary {Device::shared(), traceSource()};
    const auto described = library.compilationInfo().describe();

    check(!library.isValid());
    check(contains(described, "traces rays"), described);

    if (hasRayQueries())
        check(contains(described, "Dxc::enableFromOnlineResource"), described);
};

auto tSniffsTheSource =
    test("RayQueryD3D12/aRayQueryInTheTextIsEnoughToNeedDxc") = []
{
    if (!Device::shared().isValid())
        return;

    auto restore = RestoreDxcOptions {};
    Dxc::setOptions({});

    auto source = traceSource();
    source.usesRayQueries = false;

    check(!ShaderLibrary {Device::shared(), source}.isValid());
};

auto tPrecompilesAtShaderModel65 =
    test("RayQueryD3D12/theBuildCompilesARayQueryToDxilAtShaderModel65") = []
{
    const auto directory = testDxcDirectory();

    if (!directory)
        return;

    auto compiler = ShaderCompiler::Detail::DxilCompiler {*directory, {"-O1"}};

    if (!compiler.isValid())
        return;

    const auto blob =
        compiler.compile(traceKernel, "computeMain", ShaderStage::Compute);

    check(blob.succeeded, blob.log);
    check(Precompiled::containerFormat(blob.bytes.data(),
                                       (std::size_t) blob.bytes.size())
          == Precompiled::D3D12Format::dxil);
};

auto tStructuresAreInvalidWithoutSupport =
    test("RayQueryD3D12/structuresFollowTheDeviceSupport") = []
{
    if (!Device::shared().isValid())
        return;

    auto quad = Quad {};
    auto scene = TopLevelAccelerationStructure {Device::shared(), 4};
    const auto native = !Device::shared().usesRayQueryFallback();

    check(Device::shared().supportsRayQueries() || !native);
    check(quad.structure.isValid());
    check(scene.isValid());
    check(scene.capacity() == 4);
    check((quad.structure.computeFallback() == nullptr) == native);
    check((quad.structure.gpuAddress() != 0) == native);
};

auto tClosestHits = test("RayQueryD3D12/closestHitsReportWhatTheyHit") = []
{
    auto fixture = Fixture {};

    if (!fixture.isReady())
        return;

    auto quad = Quad {};
    auto stack = Stack {};
    auto scene = TopLevelAccelerationStructure {Device::shared(), 4};

    check(quad.structure.isValid() && stack.structure.isValid() && scene.isValid());

    const auto instances = Vector<AccelerationStructureInstance> {
        {.transform = placedAt(0.f, 0.f, -5.f),
         .geometry = &quad.structure,
         .id = 7,
         .mask = 0x1u},
        {.transform = placedAt(10.f, 0.f, -8.f, 2.f),
         .geometry = &quad.structure,
         .id = 42,
         .mask = 0x2u},
        {.transform = placedAt(20.f, 0.f, -5.f),
         .geometry = &stack.structure,
         .id = 99,
         .mask = 0x4u},
    };

    auto commands = Device::shared().makeCommandBuffer();
    commands.build(quad.structure);
    commands.build(stack.structure);
    commands.build(scene, {instances.data(), (std::size_t) instances.size()});

    check(scene.isBuilt());
    check(scene.size() == 3);

    const auto rays = Vector<RayRecord> {
        downFrom(0.6f, 0.2f),
        downFrom(0.2f, 0.6f),
        downFrom(11.2f, 0.4f),
        upFrom(0.6f, 0.2f, -10.f),
        downFrom(0.6f, 0.2f, 0x2u),
        downFrom(11.2f, 0.4f, 0x1u),
        downFrom(5.f, 5.f),
        downFrom(20.3f, 0.3f, 0x4u),
        withMode(upFrom(0.6f, 0.2f, -10.f), cullBackFaces),
        withMode(downFrom(0.6f, 0.2f), cullBackFaces),
    };

    const auto hits = fixture.tracer->trace(commands, scene, rays);

    checkHit(hits[0], 7, 5.f, 0, 0.4f, 0.2f);
    checkHit(hits[1], 7, 5.f, 1, 0.2f, 0.4f);
    checkHit(hits[2], 42, 8.f, 0, 0.4f, 0.2f);
    checkHit(hits[3], 7, 5.f, 0, 0.4f, 0.2f, false);
    checkMiss(hits[4]);
    checkMiss(hits[5]);
    checkMiss(hits[6]);
    checkHit(hits[7], 99, 5.f, 0, 0.325f, 0.325f);
    checkMiss(hits[8]);
    checkHit(hits[9], 7, 5.f, 0, 0.4f, 0.2f);
};

auto tCandidateLoop =
    test("RayQueryD3D12/theCandidateLoopSeesOnlyNonOpaqueRunsAndDecides") = []
{
    auto fixture = Fixture {};

    if (!fixture.isReady())
        return;

    auto stack = Stack {};
    auto scene = TopLevelAccelerationStructure {Device::shared(), 1};
    const auto instance =
        AccelerationStructureInstance {.transform = placedAt(0.f, 0.f, -5.f),
                                       .geometry = &stack.structure,
                                       .id = 3};

    auto commands = Device::shared().makeCommandBuffer();
    commands.build(stack.structure);
    commands.build(scene, {&instance, 1});

    const auto rays = Vector<RayRecord> {
        withMode(downFrom(0.3f, 0.3f), candidateLoop, 0b010u),
        withMode(downFrom(0.3f, 0.3f), candidateLoop, 0u),
        withMode(downFrom(0.3f, 0.3f), candidateLoop, 0b111u),
        withMode(downFrom(0.3f, 0.3f), acceptFirst),
        withMode(downFrom(5.f, 5.f), acceptFirst),
    };

    const auto hits = fixture.tracer->trace(commands, scene, rays);

    checkHit(hits[0], 3, 6.f, 1, 0.325f, 0.325f);
    check(hits[0].candidates >= 2 && hits[0].candidates <= 3,
          Strings::concat("candidates ", hits[0].candidates));
    check(hits[0].opaqueCandidates == 0);

    checkHit(hits[1], 3, 8.f, 0, 0.325f, 0.325f, true, 1);
    check(hits[1].candidates == 3,
          Strings::concat("candidates ", hits[1].candidates));
    check(hits[1].opaqueCandidates == 0);

    checkHit(hits[2], 3, 5.f, 0, 0.325f, 0.325f);

    check(hits[3].hit == 1);
    check(hits[3].distance > 4.9f && hits[3].distance < 8.1f);
    checkMiss(hits[4]);
};

auto tTopLevelRefit = test("RayQueryD3D12/aTopLevelRefitMovesItsInstances") = []
{
    auto fixture = Fixture {};

    if (!fixture.isReady())
        return;

    auto quad = Quad {};
    auto scene = TopLevelAccelerationStructure {
        Device::shared(), 2, AccelerationStructureUsage::Refittable};
    auto instance = AccelerationStructureInstance {
        .transform = placedAt(0.f, 0.f, -5.f), .geometry = &quad.structure, .id = 5};

    const auto rays = Vector<RayRecord> {downFrom(0.6f, 0.2f)};

    auto first = Device::shared().makeCommandBuffer();
    first.build(quad.structure);
    first.build(scene, {&instance, 1});
    checkHit(fixture.tracer->trace(first, scene, rays)[0], 5, 5.f, 0, 0.4f, 0.2f);

    instance.transform = placedAt(0.f, 0.f, -3.f);

    auto second = Device::shared().makeCommandBuffer();
    second.refit(scene, {&instance, 1});
    checkHit(fixture.tracer->trace(second, scene, rays)[0], 5, 3.f, 0, 0.4f, 0.2f);

    instance.transform = placedAt(50.f, 0.f, -3.f);

    auto third = Device::shared().makeCommandBuffer();
    third.refit(scene, {&instance, 1});
    checkMiss(fixture.tracer->trace(third, scene, rays)[0]);
};

auto tBottomLevelRefit = test("RayQueryD3D12/aBottomLevelRefitMovesItsVertices") = []
{
    auto fixture = Fixture {};

    if (!fixture.isReady())
        return;

    auto quad = Quad {AccelerationStructureUsage::Refittable};
    auto scene = TopLevelAccelerationStructure {Device::shared(), 1};
    const auto instance = AccelerationStructureInstance {
        .transform = placedAt(0.f, 0.f, -5.f), .geometry = &quad.structure, .id = 1};

    const auto rays = Vector<RayRecord> {downFrom(0.6f, 0.2f)};

    auto first = Device::shared().makeCommandBuffer();
    first.build(quad.structure);
    first.build(scene, {&instance, 1});
    checkHit(fixture.tracer->trace(first, scene, rays)[0], 1, 5.f, 0, 0.4f, 0.2f);

    auto moved = Vector<float> {};

    for (auto value: quadVertices)
        moved.add(value);

    for (auto vertex = 0; vertex < 4; ++vertex)
        moved[vertex * 6 + 2] = -1.f;

    quad.vertices.update(moved.data(),
                         (std::int64_t) (moved.size() * sizeof(float)));

    auto second = Device::shared().makeCommandBuffer();
    second.refit(quad.structure);
    second.build(scene, {&instance, 1});
    checkHit(fixture.tracer->trace(second, scene, rays)[0], 1, 6.f, 0, 0.4f, 0.2f);
};

namespace
{
// A full-screen triangle whose pixel shader traces the unit quad. The
// structures are built on the frame, ahead of the pass that traces them.
struct PixelTraceView final : GPUView
{
    PixelTraceView()
        : library(Device::shared().makeShaderLibrary(pixelTraceSource()))
        , triangle(Device::shared().makeBuffer(fullScreenTriangle))
        , scene(Device::shared(), 1)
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
        const auto instance =
            AccelerationStructureInstance {.transform = placedAt(0.f, 0.f, -5.f),
                                           .geometry = &quad.structure,
                                           .id = 7};

        frame.build(quad.structure);
        frame.build(scene, {&instance, 1});

        auto pass = frame.beginPass({{0.f, 0.f, 1.f, 1.f}});
        pass.setPipeline(pipeline);
        pass.setFragmentAccelerationStructure(scene, 0);
        pass.setVertexBuffer(triangle);
        pass.draw(3);
    }

    static constexpr float fullScreenTriangle[] = {-1.f, -1.f, 3.f, -1.f, -1.f, 3.f};

    ShaderLibrary library;
    Buffer triangle;
    Quad quad;
    TopLevelAccelerationStructure scene;
    RenderPipeline pipeline;
};
} // namespace

auto tPixelShaderTraces =
    test("RayQueryD3D12/aPixelShaderTracesTheFrameBuiltScene") = []
{
    auto restore = RestoreDxcOptions {};

    if (!hasRayQueries() || !enableDxc())
        return;

    auto view = PixelTraceView {};

    check(view.pipeline.isValid(), view.library.compilationInfo().describe());

    if (!view.pipeline.isValid())
        return;

    view.setBounds({0.f, 0.f, 40.f, 40.f});

    auto image = view.renderToImage(1.f);

    check(image.isValid());
    check(image.width() == 40);

    const auto green = countPixels(image, isGreen);
    const auto red = countPixels(image, isRed);

    check(green == 20 * 20, Strings::concat("green ", green));
    check(red == 40 * 40 - 20 * 20, Strings::concat("red ", red));
    check(isGreen(image.at(20, 20)));
    check(isRed(image.at(2, 2)));
};
} // namespace RayQueryD3D12Tests
