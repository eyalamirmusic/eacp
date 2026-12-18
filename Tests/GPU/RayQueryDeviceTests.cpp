#include "Common.h"
#include "RayQueryPaths.h"

#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/GPU/RayTracing/ComputeAccelerationStructure.h>
#include <eacp/TestSupport/GPUBuffers.h>

#ifdef _WIN32
#include <eacp/GPU/Shader/PrecompiledShaders.h>
#endif

#include <cmath>
#include <cstdint>
#include <functional>
#include <source_location>
#include <string>
#include <utility>

// Ray queries written in the shader EDSL (Codegen/RayQuery.h) and run on
// whichever backend the build has: what a closest hit reports from either
// side of a triangle (distance, barycentrics, primitive and geometry index,
// instance id, facing), instance masks, back-face culling, the candidate loop
// that only non-opaque runs reach, traceAnyHit, refits of both levels, a
// fragment shader tracing through its member, and every device tracing.
//
// Each tracing case runs on every path the device has (onEveryPath): hardware
// ray queries where Device::supportsRayQueries() is true (on D3D12 only where
// DXC, which every hardware ray-query shader compiles through, loads), then
// the compute fallback, forced, on every device. RayQueryPathTests compares
// the two ray for ray. The per-backend suites (RayQueryMetal, RayQueryD3D12,
// RayQueryVulkan) pin the hardware structures under hand-written shaders.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace RayQueryPaths;

namespace RayQueryDeviceTests
{
namespace
{
constexpr auto rayFar = 100.f;
constexpr auto pixelSize = 40;

// What each ray leaves behind: three records of four floats.
struct HitRecord
{
    float hit;
    float distance;
    float u;
    float v;
    float primitiveIndex;
    float geometryIndex;
    float instanceId;
    float frontFace;
    float candidatesSeen;
    float opaqueCandidatesSeen;
    float anyHit;
    float unused;
};

static_assert(sizeof(HitRecord) == 12 * sizeof(float));

struct RayRecord
{
    float origin[3];
    float tMin = 0.f;
    float direction[3];
    float tMax = rayFar;
};

enum class Trace
{
    closest,
    candidates,
    anyHit,
    anyHitCandidates
};

// One ray per thread, read as (origin, tMin) and (direction, tMax), traced
// the way `trace` says. A candidate test commits a candidate whose primitive
// index is a set bit of `accept`, counting what it saw and how many of those
// came from a run other than the first (the opaque one in every scene here).
struct TraceKernel final : ComputeProgram
{
    explicit TraceKernel(Trace chosenTrace, RayQueryOptions chosenOptions = {})
        : trace(chosenTrace)
        , options(chosenOptions)
    {
        compile();
    }

    void define() override
    {
        auto i = threadId();
        auto start = rays.read4(i * 2u);
        auto toward = rays.read4(i * 2u + 1u);
        auto ray = RayDescription {start.xyz(), start.w(), toward.xyz(), toward.w()};

        auto seen = var(0u);
        auto opaqueSeen = var(0u);

        auto acceptListed = [&](const RayQueryCandidate& candidate) -> Bool
        {
            seen += 1u;
            opaqueSeen += candidate.geometryIndex;
            return ((accept >> candidate.primitiveIndex) & 1u) != 0u;
        };

        auto hitRecord = float4(constant(0.f), 0.f, 0.f, 0.f);
        auto idRecord = float4(constant(0.f), 0.f, 0.f, 0.f);
        auto anyHit = constant(0.f);

        if (trace == Trace::closest || trace == Trace::candidates)
        {
            auto hit = trace == Trace::closest
                           ? traceRay(scene, ray, mask, options)
                           : traceRay(scene, ray, mask, options, acceptListed);

            hitRecord = float4(select(hit.hit, 1.f, 0.f),
                               hit.distance,
                               hit.barycentrics.x(),
                               hit.barycentrics.y());
            idRecord = float4(toFloat(hit.primitiveIndex),
                              toFloat(hit.geometryIndex),
                              toFloat(hit.instanceId),
                              select(hit.frontFace, 1.f, 0.f));
        }
        else
        {
            auto blocked = trace == Trace::anyHit
                               ? traceAnyHit(scene, ray, mask)
                               : traceAnyHit(scene, ray, mask, acceptListed);
            anyHit = select(blocked, 1.f, 0.f);
        }

        write(output, i * 3u, hitRecord);
        write(output, i * 3u + 1u, idRecord);
        write(output,
              i * 3u + 2u,
              float4(toFloat(seen.get()), toFloat(opaqueSeen.get()), anyHit, 0.f));
    }

    Trace trace;
    RayQueryOptions options;

    Uniform<InputBuffer> rays;
    Uniform<AccelerationStructure> scene;
    Uniform<OutputBuffer> output;
    Uniform<UInt> mask;
    Uniform<UInt> accept;

    EACP_SHADER(rays, scene, output, mask, accept)
};

// Each pixel of a pixelSize square target traces down -z from (x, y) in
// [-1.5, 1.5], so a unit square at the origin covers its middle third. The
// fragment is (hit, distance, instance id, front face).
struct PixelTracer final : ShaderProgram
{
    PixelTracer() { compile(); }

    void define() override
    {
        auto position = vertexInput(&QuadVertex::position);
        setPosition(float4(position, 0.f, 1.f));

        auto at = fragmentCoordinate().xy() / (float) pixelSize * 3.f - 1.5f;
        auto ray =
            RayDescription {float3(at, 5.f), constant(0.f), down, constant(rayFar)};
        auto hit = traceRay(scene, ray, 0xffu);

        setFragment(float4(select(hit.hit, 1.f, 0.f),
                           hit.distance,
                           toFloat(hit.instanceId),
                           select(hit.frontFace, 1.f, 0.f)));
    }

    Uniform<AccelerationStructure> scene;
    Uniform<Float3> down;

    EACP_SHADER(scene, down)
};

// The square [-1, 1]^2 at z = 0 as two triangles, both counter-clockwise seen
// from +z, from a vertex buffer whose position is followed by a padding float
// and 16-bit indices. Triangle 0 is (-1,-1) (1,-1) (-1,1), triangle 1 is
// (1,-1) (1,1) (-1,1).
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

// A second run beside the square, unindexed: (4,-1) (6,-1) (4,1).
const float sideTriangle[] = {4.f, -1.f, 0.f, 6.f, -1.f, 0.f, 4.f, 1.f, 0.f};

// Three non-opaque triangles stacked down z at 0, -1 and -2, then an opaque
// one at -3 as a run of its own, all covering [-1, 1]^2.
const float stackVertices[] = {
    -1.f, -1.f, 0.f,  3.f, -1.f, 0.f,  -1.f, 3.f, 0.f, //
    -1.f, -1.f, -1.f, 3.f, -1.f, -1.f, -1.f, 3.f, -1.f, //
    -1.f, -1.f, -2.f, 3.f, -1.f, -2.f, -1.f, 3.f, -2.f, //
};

const float backstopVertices[] = {
    -1.f, -1.f, -3.f, 3.f, -1.f, -3.f, -1.f, 3.f, -3.f};

constexpr auto leftId = 7u;
constexpr auto rightId = 0x123456u;
constexpr auto pairId = 3u;
constexpr auto stackId = 11u;

constexpr auto leftMask = 1u;
constexpr auto rightMask = 2u;
constexpr auto pairMask = 4u;

RayTracingTriangles squareRun(const Buffer& vertices, const Buffer& indices)
{
    return {.vertices = BufferRange::of(vertices),
            .vertexCount = 4,
            .vertexStride = sizeof(PaddedVertex),
            .indices = BufferRange::of(indices),
            .indexCount = 6,
            .indexFormat = IndexFormat::UInt16};
}

struct Square
{
    explicit Square(
        AccelerationStructureUsage usage = AccelerationStructureUsage::Static)
        : vertices(Device::shared().makeBuffer(squareVertices))
        , indices(Device::shared().makeBuffer(squareIndices, BufferUsage::Index))
        , structure(Device::shared(), {squareRun(vertices, indices)}, usage)
    {
    }

    Buffer vertices;
    Buffer indices;
    BottomLevelAccelerationStructure structure;
};

// The square as geometry 0 and the side triangle as geometry 1.
struct Pair
{
    Pair()
        : vertices(Device::shared().makeBuffer(squareVertices))
        , indices(Device::shared().makeBuffer(squareIndices, BufferUsage::Index))
        , side(Device::shared().makeBuffer(sideTriangle))
        , structure(Device::shared(),
                    {squareRun(vertices, indices),
                     {.vertices = BufferRange::of(side), .vertexCount = 3}})
    {
    }

    Buffer vertices;
    Buffer indices;
    Buffer side;
    BottomLevelAccelerationStructure structure;
};

// The non-opaque stack as geometry 0, the opaque backstop as geometry 1.
struct Stack
{
    Stack()
        : vertices(Device::shared().makeBuffer(stackVertices))
        , backstop(Device::shared().makeBuffer(backstopVertices))
        , structure(Device::shared(),
                    {{.vertices = BufferRange::of(vertices),
                      .vertexCount = 9,
                      .opaque = false},
                     {.vertices = BufferRange::of(backstop), .vertexCount = 3}})
    {
    }

    Buffer vertices;
    Buffer backstop;
    BottomLevelAccelerationStructure structure;
};

// Left: the square at x = -3, mask 1. Right: the square doubled at (3, 0, -2),
// mask 2. Pair: at y = 10, mask 4.
Maths::Mat4 leftPlacement()
{
    return Maths::Mat4::translation({-3.f, 0.f, 0.f});
}

Maths::Mat4 rightPlacement()
{
    return Maths::Mat4::translation({3.f, 0.f, -2.f}) * Maths::Mat4::scale(2.f);
}

Maths::Mat4 pairPlacement()
{
    return Maths::Mat4::translation({0.f, 10.f, 0.f});
}

RayRecord downward(float x, float y, float z = 5.f, float tMax = rayFar)
{
    return {.origin = {x, y, z}, .direction = {0.f, 0.f, -1.f}, .tMax = tMax};
}

RayRecord upward(float x, float y, float z = -5.f)
{
    return {.origin = {x, y, z}, .direction = {0.f, 0.f, 1.f}};
}

using Recording = std::function<void(CommandBuffer&)>;

// The builds `record` makes, then one pass tracing every ray, on one command
// buffer.
Vector<HitRecord> traceAll(
    TraceKernel& kernel,
    const TopLevelAccelerationStructure& scene,
    const Vector<RayRecord>& rays,
    std::uint32_t mask = 0xffu,
    std::uint32_t accept = 0u,
    const Recording& record = [](CommandBuffer&) {})
{
    const auto count = (int) rays.size();
    auto rayBuffer = storageBufferOf(rays);
    auto hits = outputBuffer<HitRecord>(count);

    kernel.rays = rayBuffer;
    kernel.output = hits;
    kernel.scene = scene;
    kernel.mask = mask;
    kernel.accept = accept;

    auto commands = Device::shared().makeCommandBuffer();
    record(commands);

    {
        auto pass = commands.beginCompute();
        pass.dispatch(kernel, count);
    }

    commands.commit();
    return readBack<HitRecord>(hits, count);
}

bool near(float value, float expected)
{
    return std::abs(value - expected) < 1.0e-4f;
}

std::string describe(const HitRecord& hit)
{
    return Strings::format(
        "hit {} distance {} uv ({}, {}) primitive {} geometry {} instance {} "
        "front {} seen {} opaque seen {} any {}",
        hit.hit,
        hit.distance,
        hit.u,
        hit.v,
        hit.primitiveIndex,
        hit.geometryIndex,
        hit.instanceId,
        hit.frontFace,
        hit.candidatesSeen,
        hit.opaqueCandidatesSeen,
        hit.anyHit);
}

struct Expected
{
    float distance;
    std::uint32_t instance;
    std::uint32_t primitive;
    float u;
    float v;
    bool front = true;
    std::uint32_t geometry = 0;
};

void checkHit(const HitRecord& hit,
              const Expected& expected,
              const std::source_location& location = std::source_location::current())
{
    const auto matches = hit.hit == 1.f && near(hit.distance, expected.distance)
                         && hit.instanceId == (float) expected.instance
                         && hit.primitiveIndex == (float) expected.primitive
                         && hit.geometryIndex == (float) expected.geometry
                         && near(hit.u, expected.u) && near(hit.v, expected.v)
                         && hit.frontFace == (expected.front ? 1.f : 0.f);

    check(matches, describe(hit), location);
}

void checkMiss(
    const HitRecord& hit,
    float tMax = rayFar,
    const std::source_location& location = std::source_location::current())
{
    const auto matches = hit.hit == 0.f && near(hit.distance, tMax)
                         && hit.primitiveIndex == 0.f && hit.instanceId == 0.f
                         && hit.u == 0.f && hit.v == 0.f;

    check(matches, describe(hit), location);
}

struct Placed
{
    Placed()
        : scene(Device::shared(), 3)
    {
        instances[0] = {.transform = leftPlacement(),
                        .geometry = &square.structure,
                        .id = leftId,
                        .mask = leftMask};
        instances[1] = {.transform = rightPlacement(),
                        .geometry = &square.structure,
                        .id = rightId,
                        .mask = rightMask};
        instances[2] = {.transform = pairPlacement(),
                        .geometry = &pair.structure,
                        .id = pairId,
                        .mask = pairMask};
    }

    void build(CommandBuffer& commands)
    {
        commands.build(square.structure);
        commands.build(pair.structure);
        commands.build(scene, instances);
    }

    Square square;
    Pair pair;
    TopLevelAccelerationStructure scene;
    AccelerationStructureInstance instances[3];
};

struct StackScene
{
    StackScene()
        : scene(Device::shared(), 2)
    {
        instances[0] = {.transform = Maths::Mat4 {},
                        .geometry = &stack.structure,
                        .id = stackId};
        instances[1] = {.transform = Maths::Mat4::translation({10.f, 0.f, 0.f}),
                        .geometry = &square.structure,
                        .id = leftId};
    }

    void build(CommandBuffer& commands)
    {
        commands.build(stack.structure);
        commands.build(square.structure);
        commands.build(scene, instances);
    }

    Stack stack;
    Square square;
    TopLevelAccelerationStructure scene;
    AccelerationStructureInstance instances[2];
};
} // namespace

auto tClosestHit = testOnEveryPath("RayQueryDevice/closestHitReportsWhatItHit") = []
{
    auto placed = Placed {};
    auto kernel = TraceKernel {Trace::closest};
    kernel.prepare();
    check(kernel.isValid());

    auto rays = Vector<RayRecord> {downward(-3.5f, -0.5f),
                                   upward(-3.5f, -0.5f),
                                   downward(3.5f, 1.f),
                                   upward(3.5f, 1.f, -6.f),
                                   downward(4.5f, 9.5f),
                                   downward(-0.5f, 10.25f),
                                   downward(0.f, 0.f),
                                   downward(-3.5f, -0.5f, 5.f, 4.f)};

    auto hits = traceAll(kernel,
                         placed.scene,
                         rays,
                         0xffu,
                         0u,
                         [&](CommandBuffer& commands) { placed.build(commands); });

    checkHit(hits[0], {5.f, leftId, 0, 0.25f, 0.25f});
    checkHit(hits[1], {5.f, leftId, 0, 0.25f, 0.25f, false});
    checkHit(hits[2], {7.f, rightId, 1, 0.375f, 0.375f});
    checkHit(hits[3], {4.f, rightId, 1, 0.375f, 0.375f, false});
    checkHit(hits[4], {5.f, pairId, 0, 0.25f, 0.25f, true, 1});
    checkHit(hits[5], {5.f, pairId, 0, 0.25f, 0.625f});
    checkMiss(hits[6]);
    checkMiss(hits[7], 4.f);
};

// A top level of no instances still builds, and every query misses it.
auto tEmptyScene = testOnEveryPath("RayQueryDevice/anEmptySceneMissesEveryRay") = []
{
    auto scene = TopLevelAccelerationStructure {Device::shared(), 1};
    auto closest = TraceKernel {Trace::closest};
    auto shadow = TraceKernel {Trace::anyHit};
    closest.prepare();
    shadow.prepare();

    auto rays = Vector<RayRecord> {downward(0.f, 0.f), upward(1.f, 2.f)};
    auto misses =
        traceAll(closest,
                 scene,
                 rays,
                 0xffu,
                 0u,
                 [&](CommandBuffer& commands) { commands.build(scene, {}); });
    auto blocked = traceAll(shadow, scene, rays);

    check(scene.isBuilt() && scene.size() == 0);

    for (auto index = 0; index < 2; ++index)
    {
        checkMiss(misses[index]);
        check(blocked[index].anyHit == 0.f, describe(blocked[index]));
    }
};

// A top level rebuilt with no instances forgets the ones it held, and one
// built empty refits to empty again.
auto tRebuiltEmpty =
    testOnEveryPath("RayQueryDevice/aSceneRebuiltEmptyMissesEveryRay") = []
{
    auto square = Square {};
    auto scene = TopLevelAccelerationStructure {
        Device::shared(), 2, AccelerationStructureUsage::Refittable};
    AccelerationStructureInstance instances[] = {
        {.transform = leftPlacement(), .geometry = &square.structure, .id = leftId},
    };

    auto kernel = TraceKernel {Trace::closest};
    kernel.prepare();

    auto rays = Vector<RayRecord> {downward(-3.5f, -0.5f), upward(-3.5f, -0.5f)};
    auto before = traceAll(kernel,
                           scene,
                           rays,
                           0xffu,
                           0u,
                           [&](CommandBuffer& commands)
                           {
                               commands.build(square.structure);
                               commands.build(scene, instances);
                           });

    checkHit(before[0], {5.f, leftId, 0, 0.25f, 0.25f});

    auto emptied =
        traceAll(kernel,
                 scene,
                 rays,
                 0xffu,
                 0u,
                 [&](CommandBuffer& commands) { commands.build(scene, {}); });

    check(scene.isBuilt() && scene.size() == 0);

    auto refitted =
        traceAll(kernel,
                 scene,
                 rays,
                 0xffu,
                 0u,
                 [&](CommandBuffer& commands) { commands.refit(scene, {}); });

    check(scene.isBuilt() && scene.size() == 0);

    for (auto index = 0; index < 2; ++index)
    {
        checkMiss(emptied[index]);
        checkMiss(refitted[index]);
    }
};

// A ray down onto the left square, traced by `kernel` into `hits` as one
// dispatch of an open pass.
void traceLeftSquare(ComputePass& pass,
                     TraceKernel& kernel,
                     const Buffer& rays,
                     const Buffer& hits)
{
    kernel.rays = rays;
    kernel.output = hits;
    kernel.mask = 0xffu;
    kernel.accept = 0u;
    pass.dispatch(kernel, 1);
}

// A scene member left unassigned, or holding a structure not yet built, binds
// the empty scene rather than nothing: every ray misses, even right after a
// dispatch in the same pass traced a built scene at that slot.
auto tUnbound =
    testOnEveryPath("RayQueryDevice/anUnassignedOrUnbuiltSceneMissesEveryRay") = []
{
    auto square = Square {};
    auto built = TopLevelAccelerationStructure {Device::shared(), 1};
    auto unbuilt = TopLevelAccelerationStructure {Device::shared(), 1};
    AccelerationStructureInstance instances[] = {
        {.transform = leftPlacement(), .geometry = &square.structure, .id = leftId},
    };

    auto assigned = TraceKernel {Trace::closest};
    auto unassigned = TraceKernel {Trace::closest};
    assigned.prepare();
    unassigned.prepare();

    auto rays = storageBufferOf(Vector<RayRecord> {downward(-3.5f, -0.5f)});
    auto first = outputBuffer<HitRecord>(1);
    auto second = outputBuffer<HitRecord>(1);
    auto third = outputBuffer<HitRecord>(1);

    auto commands = Device::shared().makeCommandBuffer();
    commands.build(square.structure);
    commands.build(built, instances);

    {
        auto pass = commands.beginCompute();
        assigned.scene = built;
        traceLeftSquare(pass, assigned, rays, first);
        assigned.scene = unbuilt;
        traceLeftSquare(pass, assigned, rays, second);
        traceLeftSquare(pass, unassigned, rays, third);
    }

    commands.commit();

    checkHit(readBack<HitRecord>(first, 1)[0], {5.f, leftId, 0, 0.25f, 0.25f});
    checkMiss(readBack<HitRecord>(second, 1)[0]);
    checkMiss(readBack<HitRecord>(third, 1)[0]);
};

// A kernel prepared on one path, handed a scene made on the other after
// Device::setRayQueryFallback changed, traces the empty scene: every ray
// misses, either way round.
auto tOtherPath = test("RayQueryDevice/aSceneFromTheOtherPathMissesEveryRay") = []
{
    auto compiler = RayQueryCompiler {};

    if (!Device::shared().isValid() || !hardwarePathRuns(compiler))
        return;

    for (const auto kernelOnFallback: {false, true})
    {
        auto kernel = TraceKernel {Trace::closest};

        {
            auto path = ScopedRayQueryPath {kernelOnFallback};
            kernel.prepare();
        }

        auto path = ScopedRayQueryPath {!kernelOnFallback};
        auto square = Square {};
        auto scene = TopLevelAccelerationStructure {Device::shared(), 1};
        AccelerationStructureInstance instances[] = {
            {.transform = leftPlacement(),
             .geometry = &square.structure,
             .id = leftId},
        };

        auto hits = traceAll(kernel,
                             scene,
                             {downward(-3.5f, -0.5f)},
                             0xffu,
                             0u,
                             [&](CommandBuffer& commands)
                             {
                                 commands.build(square.structure);
                                 commands.build(scene, instances);
                             });

        checkMiss(hits[0]);
    }
};

auto tMasks =
    testOnEveryPath("RayQueryDevice/aMaskSharingNoBitExcludesTheInstance") = []
{
    auto placed = Placed {};
    auto kernel = TraceKernel {Trace::closest};
    kernel.prepare();

    auto rays = Vector<RayRecord> {
        downward(-3.5f, -0.5f), downward(3.5f, 1.f), downward(4.5f, 9.5f)};

    auto build = [&](CommandBuffer& commands) { placed.build(commands); };
    auto left = traceAll(kernel, placed.scene, rays, leftMask, 0u, build);
    auto rightAndPair = traceAll(kernel, placed.scene, rays, rightMask | pairMask);
    auto none = traceAll(kernel, placed.scene, rays, 0x80u);

    checkHit(left[0], {5.f, leftId, 0, 0.25f, 0.25f});
    checkMiss(left[1]);
    checkMiss(left[2]);

    checkMiss(rightAndPair[0]);
    checkHit(rightAndPair[1], {7.f, rightId, 1, 0.375f, 0.375f});
    checkHit(rightAndPair[2], {5.f, pairId, 0, 0.25f, 0.25f, true, 1});

    for (const auto& hit: none)
        checkMiss(hit);
};

auto tCullBack =
    testOnEveryPath("RayQueryDevice/cullingBackFacesPassesThroughThem") = []
{
    auto placed = Placed {};
    auto kernel = TraceKernel {Trace::closest, {.cullBackFaces = true}};
    kernel.prepare();

    // Seen from below, either square is a back face.
    auto rays = Vector<RayRecord> {
        downward(-3.5f, -0.5f), upward(-3.5f, -0.5f), upward(3.5f, 1.f, -6.f)};

    auto hits = traceAll(kernel,
                         placed.scene,
                         rays,
                         0xffu,
                         0u,
                         [&](CommandBuffer& commands) { placed.build(commands); });

    checkHit(hits[0], {5.f, leftId, 0, 0.25f, 0.25f});
    checkMiss(hits[1]);
    checkMiss(hits[2]);
};

auto tCandidates = testOnEveryPath(
    "RayQueryDevice/theCandidateLoopDecidesNonOpaqueTrianglesOnly") = []
{
    auto stacked = StackScene {};
    auto kernel = TraceKernel {Trace::candidates};
    kernel.prepare();
    check(kernel.isValid());

    auto rays = Vector<RayRecord> {downward(-0.5f, -0.5f), downward(9.5f, -0.5f)};
    auto build = [&](CommandBuffer& commands) { stacked.build(commands); };

    // Nothing accepted: the ray passes all three and stops at the backstop,
    // which, being opaque, never reaches the test. Neither does the opaque
    // square beside the stack.
    auto rejected = traceAll(kernel, stacked.scene, rays, 0xffu, 0u, build);
    checkHit(rejected[0], {8.f, stackId, 0, 0.125f, 0.125f, true, 1});
    check(rejected[0].candidatesSeen == 3.f, describe(rejected[0]));
    check(rejected[0].opaqueCandidatesSeen == 0.f, describe(rejected[0]));
    checkHit(rejected[1], {5.f, leftId, 0, 0.25f, 0.25f});
    check(rejected[1].candidatesSeen == 0.f, describe(rejected[1]));

    // Only the middle one accepted: it is the closest hit, and the one in
    // front of it was seen and turned down on the way.
    auto middle = traceAll(kernel, stacked.scene, rays, 0xffu, 0b010u);
    checkHit(middle[0], {6.f, stackId, 1, 0.125f, 0.125f});
    check(middle[0].candidatesSeen >= 2.f && middle[0].candidatesSeen <= 3.f,
          describe(middle[0]));
    check(middle[0].opaqueCandidatesSeen == 0.f, describe(middle[0]));

    auto all = traceAll(kernel, stacked.scene, rays, 0xffu, 0b111u);
    checkHit(all[0], {5.f, stackId, 0, 0.125f, 0.125f});
};

auto tClosestHitIsOpaque =
    testOnEveryPath("RayQueryDevice/withoutACandidateTestEveryTriangleIsOpaque") = []
{
    auto stacked = StackScene {};
    auto kernel = TraceKernel {Trace::closest};
    kernel.prepare();

    auto hits = traceAll(kernel,
                         stacked.scene,
                         {downward(-0.5f, -0.5f)},
                         0xffu,
                         0u,
                         [&](CommandBuffer& commands) { stacked.build(commands); });

    checkHit(hits[0], {5.f, stackId, 0, 0.125f, 0.125f});
};

auto tAnyHit =
    testOnEveryPath("RayQueryDevice/traceAnyHitSaysWhetherAnythingIsInTheWay") = []
{
    auto placed = Placed {};
    auto kernel = TraceKernel {Trace::anyHit};
    kernel.prepare();
    check(kernel.isValid());

    auto rays = Vector<RayRecord> {downward(-3.5f, -0.5f),
                                   downward(0.f, 0.f),
                                   downward(-3.5f, -0.5f, 5.f, 4.f),
                                   upward(3.5f, 1.f)};

    auto hits = traceAll(kernel,
                         placed.scene,
                         rays,
                         0xffu,
                         0u,
                         [&](CommandBuffer& commands) { placed.build(commands); });

    check(hits[0].anyHit == 1.f, describe(hits[0]));
    check(hits[1].anyHit == 0.f, describe(hits[1]));
    check(hits[2].anyHit == 0.f, describe(hits[2]));
    check(hits[3].anyHit == 1.f, describe(hits[3]));

    auto masked = traceAll(kernel, placed.scene, rays, rightMask);
    check(masked[0].anyHit == 0.f, describe(masked[0]));
    check(masked[3].anyHit == 1.f, describe(masked[3]));
};

auto tAnyHitCandidates =
    testOnEveryPath("RayQueryDevice/traceAnyHitAsksTheCandidateTestToo") = []
{
    auto stacked = StackScene {};
    auto kernel = TraceKernel {Trace::anyHitCandidates};
    kernel.prepare();
    check(kernel.isValid());

    // tMax stops short of the opaque backstop, so only the stack can block.
    auto rays = Vector<RayRecord> {downward(-0.5f, -0.5f, 5.f, 7.5f),
                                   downward(-0.5f, -0.5f)};
    auto build = [&](CommandBuffer& commands) { stacked.build(commands); };

    auto rejected = traceAll(kernel, stacked.scene, rays, 0xffu, 0u, build);
    check(rejected[0].anyHit == 0.f, describe(rejected[0]));
    check(rejected[1].anyHit == 1.f, describe(rejected[1]));
    check(rejected[0].opaqueCandidatesSeen == 0.f, describe(rejected[0]));

    auto last = traceAll(kernel, stacked.scene, rays, 0xffu, 0b100u);
    check(last[0].anyHit == 1.f, describe(last[0]));
};

auto tTopLevelRefit =
    testOnEveryPath("RayQueryDevice/aTopLevelRefitMovesItsInstances") = []
{
    auto square = Square {};
    auto scene = TopLevelAccelerationStructure {
        Device::shared(), 2, AccelerationStructureUsage::Refittable};

    AccelerationStructureInstance instances[] = {
        {.transform = leftPlacement(), .geometry = &square.structure, .id = leftId},
        {.transform = rightPlacement(),
         .geometry = &square.structure,
         .id = rightId},
    };

    auto kernel = TraceKernel {Trace::closest};
    kernel.prepare();

    auto rays = Vector<RayRecord> {
        downward(-3.5f, -0.5f), downward(-13.5f, -0.5f), downward(3.5f, 1.f)};

    auto before = traceAll(kernel,
                           scene,
                           rays,
                           0xffu,
                           0u,
                           [&](CommandBuffer& commands)
                           {
                               commands.build(square.structure);
                               commands.build(scene, instances);
                           });

    checkHit(before[0], {5.f, leftId, 0, 0.25f, 0.25f});
    checkMiss(before[1]);

    instances[0].transform = Maths::Mat4::translation({-13.f, 0.f, 0.f});

    auto after =
        traceAll(kernel,
                 scene,
                 rays,
                 0xffu,
                 0u,
                 [&](CommandBuffer& commands) { commands.refit(scene, instances); });

    check(scene.isBuilt() && scene.size() == 2);
    checkMiss(after[0]);
    checkHit(after[1], {5.f, leftId, 0, 0.25f, 0.25f});
    checkHit(after[2], {7.f, rightId, 1, 0.375f, 0.375f});
};

auto tBottomLevelRefit =
    testOnEveryPath("RayQueryDevice/aBottomLevelRefitMovesItsVertices") = []
{
    auto square = Square {AccelerationStructureUsage::Refittable};
    auto scene = TopLevelAccelerationStructure {Device::shared(), 1};

    AccelerationStructureInstance instances[] = {
        {.transform = leftPlacement(), .geometry = &square.structure, .id = leftId},
    };

    auto kernel = TraceKernel {Trace::closest};
    kernel.prepare();

    auto rays = Vector<RayRecord> {downward(-3.5f, -0.5f)};

    auto before = traceAll(kernel,
                           scene,
                           rays,
                           0xffu,
                           0u,
                           [&](CommandBuffer& commands)
                           {
                               commands.build(square.structure);
                               commands.build(scene, instances);
                           });

    checkHit(before[0], {5.f, leftId, 0, 0.25f, 0.25f});

    // The square two units down in object space, and its first corner pulled
    // out to (-3, -1), which moves the barycentrics the same ray reads. The
    // top level is rebuilt over the refitted bottom level, as a refit
    // changes its bounds.
    PaddedVertex lowered[4];

    for (auto index = 0; index < 4; ++index)
    {
        lowered[index] = squareVertices[index];
        lowered[index].position[2] = -2.f;
    }

    lowered[0].position[0] = -3.f;
    square.vertices.update(lowered, sizeof(lowered));

    auto after = traceAll(kernel,
                          scene,
                          rays,
                          0xffu,
                          0u,
                          [&](CommandBuffer& commands)
                          {
                              commands.refit(square.structure);
                              commands.build(scene, instances);
                          });

    // (-0.5, -0.5) = (1 - u - v)(-3, -1) + u (1, -1) + v (-1, 1): v = 0.25,
    // u = 0.5.
    checkHit(after[0], {7.f, leftId, 0, 0.5f, 0.25f});
};

auto tFragment =
    testOnEveryPath("RayQueryDevice/aFragmentShaderTracesThroughItsMember") = []
{
    auto square = Square {};
    auto scene = TopLevelAccelerationStructure {Device::shared(), 1};
    AccelerationStructureInstance instances[] = {
        {.transform =
             Maths::Mat4::translation({0.f, 0.f, -1.f}) * Maths::Mat4::scale(0.5f),
         .geometry = &square.structure,
         .id = leftId},
    };

    auto shader = PixelTracer {};
    shader.scene = scene;
    shader.down = Maths::Vec3 {0.f, 0.f, -1.f};
    shader.setVertices(fullQuad, 6);
    shader.prepare(1,
                   false,
                   PrimitiveTopology::Triangles,
                   BlendMode::None,
                   pixelFormatFor(TextureFormat::RGBA32Float));
    check(shader.pipeline().isValid());

    auto target = Device::shared().makeTexture(
        TextureDescriptor {.width = pixelSize,
                           .height = pixelSize,
                           .format = TextureFormat::RGBA32Float,
                           .renderTarget = true});

    auto pixels = Vector<float>(pixelSize * pixelSize * 4);

    auto draw = [&](Frame& frame)
    {
        frame.build(square.structure);
        frame.build(scene, instances);

        {
            auto pass = frame.beginPass(target);
            pass.draw(shader);
        }

        frame.flush();
        target.read(pixels.data());
    };

    check(runFrame(draw).isValid());

    auto pixel = [&](int x, int y)
    { return pixels.data() + (y * pixelSize + x) * 4; };

    // The square covers x and y in [-0.5, 0.5], pixels 14 to 25.
    for (auto [x, y]: {std::pair {20, 20}, std::pair {15, 24}, std::pair {24, 15}})
    {
        const auto* hit = pixel(x, y);
        check(hit[0] == 1.f && near(hit[1], 6.f) && hit[2] == (float) leftId
                  && hit[3] == 1.f,
              Strings::format(
                  "pixel {} {}: {} {} {} {}", x, y, hit[0], hit[1], hit[2], hit[3]));
    }

    for (auto [x, y]: {std::pair {2, 2}, std::pair {37, 20}, std::pair {20, 37}})
    {
        const auto* miss = pixel(x, y);
        check(miss[0] == 0.f && near(miss[1], rayFar),
              Strings::format("pixel {} {}: {} {}", x, y, miss[0], miss[1]));
    }
};

// Every valid device traces: one without ray queries takes the compute
// fallback, as does one with them where the fallback is forced, and the
// programs and the structures say which path they are on.
auto tEveryDevice = test("RayQueryDevice/everyDeviceTracesOnOnePathOrTheOther") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    auto kernel = TraceKernel {Trace::closest};
    auto shader = PixelTracer {};

    check(kernel.fitsRayQueries(device));
    check(shader.fitsRayQueries(device));

    if (!device.supportsRayQueries())
        check(device.usesRayQueryFallback());

    auto path = ScopedRayQueryPath {true};
    check(device.usesRayQueryFallback());

    kernel.prepare();
    check(kernel.isValid());
    check(kernel.usesRayQueryFallback());

    shader.setVertices(fullQuad, 6);
    shader.prepare(1,
                   false,
                   PrimitiveTopology::Triangles,
                   BlendMode::None,
                   pixelFormatFor(TextureFormat::RGBA32Float));
    check(shader.pipeline().isValid());
    check(shader.usesRayQueryFallback());

    auto square = Square {};
    auto scene = TopLevelAccelerationStructure {device, 1};
    check(square.structure.isValid()
          && square.structure.computeFallback() != nullptr);
    check(scene.isValid() && scene.computeFallback() != nullptr);
};

// A level of the fallback past what its build kernels can dispatch, in one row
// of 65535 groups on D3D12 and Vulkan, is refused before anything is made.
auto tOverLimits =
    test("RayQueryDevice/fallbackRefusesLevelsPastItsDispatchLimit") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    auto path = ScopedRayQueryPath {true};

    auto tooMany =
        TopLevelAccelerationStructure {device, ComputeTopLevel::maxInstances + 1};
    check(!tooMany.isValid() && tooMany.computeFallback() == nullptr);

    const auto indexCount = (ComputeBottomLevel::maxTriangles + 1) * 3;
    auto vertices = device.makeBuffer(squareVertices);
    auto indices = Buffer {device,
                           nullptr,
                           (std::int64_t) indexCount * sizeof(std::uint16_t),
                           BufferUsage::Storage};

    auto run = squareRun(vertices, indices);
    run.indexCount = indexCount;

    auto tooLarge = BottomLevelAccelerationStructure {device, {run}};
    check(!tooLarge.isValid() && tooLarge.computeFallback() == nullptr);

    run.indexCount = ComputeBottomLevel::maxTriangles * 3;
    check(fitsComputeFallback({&run, 1}));
};

#ifdef _WIN32
// A D3D12 hardware ray-query shader is DXC's to compile or the build's to have
// precompiled as DXIL: with neither, a device with ray queries takes the
// compute fallback, structures and programs alike, and still traces. Once DXC
// loads it takes the hardware path again.
auto tWithoutDxc =
    test("RayQueryDevice/withoutDxcADeviceWithRayQueriesTracesOnTheFallback") = []
{
    auto& device = Device::shared();

    if (!device.isValid() || !device.supportsRayQueries()
        || device.isRayQueryFallbackForced() || Precompiled::embedsDxil())
        return;

    {
        auto restore = RestoreDxcOptions {};
        Dxc::setOptions({});
        check(device.usesRayQueryFallback());

        auto placed = Placed {};
        check(placed.scene.computeFallback() != nullptr);

        auto kernel = TraceKernel {Trace::closest};
        kernel.prepare();
        check(kernel.isValid());
        check(kernel.usesRayQueryFallback());

        auto rays = Vector<RayRecord> {downward(-3.5f, -0.5f)};
        auto hits =
            traceAll(kernel,
                     placed.scene,
                     rays,
                     0xffu,
                     0u,
                     [&](CommandBuffer& commands) { placed.build(commands); });

        checkHit(hits[0], {5.f, leftId, 0, 0.25f, 0.25f});
    }

    auto compiler = RayQueryCompiler {};

    if (compiler.isReady())
        check(!device.usesRayQueryFallback());
};
#endif

} // namespace RayQueryDeviceTests
