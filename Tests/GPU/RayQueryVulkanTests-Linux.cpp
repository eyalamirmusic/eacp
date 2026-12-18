#include <eacp/Core/Utils/Environment.h>
#include <eacp/GPU/Vulkan/VulkanContext.h>
#include <eacp/TestSupport/Pixels.h>
#include "Buffers.h"
#include "Common.h"

#include <bit>
#include <cmath>
#include <cstdint>

// The Vulkan backend's acceleration structures and its binding of one, through
// hand-written GLSL with GL_EXT_ray_query: what a hit reports (distance,
// barycentrics, primitive, instance id, facing), instance masks, refits of
// both levels, the candidate loop of a non-opaque run, accept-first, and a
// fragment shader that traces. Self-skips where the device has no ray queries
// (Device::supportsRayQueries), which on a box with several Vulkan devices
// EACP_VK_SOFTWARE=1 may change by picking lavapipe.
//
// Every scene is made of one quad: two triangles in the z = 0 plane over
// [-1, 1] x [-1, 1], counter-clockwise seen from +z, which is front by eacp's
// convention.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace RayQueryVulkanTests
{
namespace
{
constexpr auto noRayFlags = 0u;
constexpr auto opaqueRayFlag = 1u;
constexpr auto terminateOnFirstHitRayFlag = 4u;
constexpr auto rejectNothing = 0xffffffffu;
constexpr auto tolerance = 1e-4f;

// clang-format off
constexpr float quadPositions[] = {
    -1.f, -1.f, 0.f,
     1.f, -1.f, 0.f,
     1.f,  1.f, 0.f,
    -1.f,  1.f, 0.f,
};
// clang-format on

constexpr std::uint32_t quadIndices[] = {0, 1, 2, 0, 2, 3};

const auto traceKernelGlsl = std::string {R"(#version 460
#extension GL_EXT_ray_query : require

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

layout(std140, set = 0, binding = 16) uniform Params
{
    uint count;
    uint rayFlags;
    uint mask;
    uint rejectPrimitive;
} params;

layout(set = 0, binding = 0) uniform accelerationStructureEXT scene;

struct Ray
{
    vec4 originAndMin;
    vec4 directionAndMax;
};

struct Hit
{
    uint hit;
    float distance;
    float u;
    float v;
    uint primitive;
    uint instance;
    uint front;
    uint geometry;
};

layout(std430, set = 0, binding = 1) readonly buffer Rays { Ray rays[]; };
layout(std430, set = 0, binding = 2) buffer Hits { Hit hits[]; };

void main()
{
    uint i = gl_GlobalInvocationID.x;

    if (i >= params.count)
        return;

    Ray ray = rays[i];

    rayQueryEXT query;
    rayQueryInitializeEXT(query, scene, params.rayFlags, params.mask,
                          ray.originAndMin.xyz, ray.originAndMin.w,
                          ray.directionAndMax.xyz, ray.directionAndMax.w);

    while (rayQueryProceedEXT(query))
    {
        if (rayQueryGetIntersectionTypeEXT(query, false)
            == gl_RayQueryCandidateIntersectionTriangleEXT
            && rayQueryGetIntersectionPrimitiveIndexEXT(query, false)
                   != params.rejectPrimitive)
            rayQueryConfirmIntersectionEXT(query);
    }

    Hit result;
    result.hit = 0u;
    result.distance = ray.directionAndMax.w;
    result.u = 0.0;
    result.v = 0.0;
    result.primitive = 0u;
    result.instance = 0u;
    result.front = 0u;
    result.geometry = 0u;

    if (rayQueryGetIntersectionTypeEXT(query, true)
        == gl_RayQueryCommittedIntersectionTriangleEXT)
    {
        vec2 barycentrics = rayQueryGetIntersectionBarycentricsEXT(query, true);
        result.hit = 1u;
        result.distance = rayQueryGetIntersectionTEXT(query, true);
        result.u = barycentrics.x;
        result.v = barycentrics.y;
        result.primitive = uint(rayQueryGetIntersectionPrimitiveIndexEXT(query, true));
        result.instance =
            uint(rayQueryGetIntersectionInstanceCustomIndexEXT(query, true));
        result.front = rayQueryGetIntersectionFrontFaceEXT(query, true) ? 1u : 0u;
        result.geometry = uint(rayQueryGetIntersectionGeometryIndexEXT(query, true));
    }

    hits[i] = result;
}
)"};

struct Params
{
    std::uint32_t count = 0;
    std::uint32_t rayFlags = opaqueRayFlag;
    std::uint32_t mask = 0xffu;
    std::uint32_t rejectPrimitive = rejectNothing;
};

struct Ray
{
    float originX, originY, originZ, minDistance;
    float directionX, directionY, directionZ, maxDistance;
};

struct Hit
{
    std::uint32_t hit;
    float distance;
    float u;
    float v;
    std::uint32_t primitive;
    std::uint32_t instance;
    std::uint32_t front;
    std::uint32_t geometry;
};

static_assert(sizeof(Ray) == 32 && sizeof(Hit) == 32);

// The hand-written shaders here trace the API's own structures, which a
// device makes only where the compute fallback is not forced.
bool hasRayQueries()
{
    return Device::shared().supportsRayQueries()
           && !Device::shared().usesRayQueryFallback();
}

Ray downFrom(float x, float y, float z, float speed = 1.f)
{
    return {x, y, z, 0.f, 0.f, 0.f, -speed, 100.f};
}

Ray upFrom(float x, float y, float z)
{
    return {x, y, z, 0.f, 0.f, 0.f, 1.f, 100.f};
}

bool near(float actual, float expected)
{
    return std::abs(actual - expected) < tolerance;
}

Maths::Mat4 placedAt(float x, float y, float z)
{
    return Maths::Mat4::translation({x, y, z});
}

ShaderSource traceKernelSource()
{
    auto source = ShaderSource::glsl(traceKernelGlsl).withCompute("main");
    source.usesRayQueries = true;
    return source;
}

struct Quad
{
    explicit Quad(
        bool opaque = true,
        AccelerationStructureUsage usage = AccelerationStructureUsage::Static)
        : positions(Device::shared().makeBuffer(quadPositions, BufferUsage::Storage))
        , indices(Device::shared().makeBuffer(quadIndices, BufferUsage::Index))
        , structure(Device::shared(),
                    {{.vertices = BufferRange::of(positions),
                      .vertexCount = 4,
                      .indices = BufferRange::of(indices),
                      .indexCount = 6,
                      .opaque = opaque}},
                    usage)
    {
    }

    Buffer positions;
    Buffer indices;
    BottomLevelAccelerationStructure structure;
};

struct Tracer
{
    Tracer()
        : library(Device::shared().makeShaderLibrary(traceKernelSource()))
        , pipeline(Device::shared().makeComputePipeline(library))
    {
    }

    Vector<Hit> trace(const TopLevelAccelerationStructure& scene,
                      const Vector<Ray>& rays,
                      Params params = {})
    {
        const auto count = static_cast<int>(rays.size());
        params.count = static_cast<std::uint32_t>(count);

        auto rayBuffer = storageBufferOf(rays);
        auto hitBuffer = outputBuffer<Hit>(count);

        auto commands = Device::shared().makeCommandBuffer();

        {
            auto pass = commands.beginCompute();
            pass.setPipeline(pipeline);
            pass.setAccelerationStructure(scene, 0);
            pass.setInputBuffer(rayBuffer, 1);
            pass.setOutputBuffer(hitBuffer, 2);
            pass.setUniform(params);
            pass.dispatch(count);
        }

        commands.commit();

        return readBack<Hit>(hitBuffer, count);
    }

    ShaderLibrary library;
    ComputePipeline pipeline;
};

void build(BottomLevelAccelerationStructure& structure)
{
    auto commands = Device::shared().makeCommandBuffer();
    commands.build(structure);
    commands.commit();
}

void build(TopLevelAccelerationStructure& structure,
           std::initializer_list<AccelerationStructureInstance> instances)
{
    auto commands = Device::shared().makeCommandBuffer();
    commands.build(structure, std::span {instances.begin(), instances.size()});
    commands.commit();
}

void refit(TopLevelAccelerationStructure& structure,
           std::initializer_list<AccelerationStructureInstance> instances)
{
    auto commands = Device::shared().makeCommandBuffer();
    commands.refit(structure, std::span {instances.begin(), instances.size()});
    commands.commit();
}

// Two instances of one quad: one where it was made with id 7, one moved to
// x = 10 and back to z = -2 with id 9, each under a mask bit of its own.
struct TwoQuadScene
{
    TwoQuadScene()
    {
        build(quad.structure);
        build(scene,
              {{.transform = placedAt(0.f, 0.f, 0.f),
                .geometry = &quad.structure,
                .id = 7,
                .mask = 0x1u},
               {.transform = placedAt(10.f, 0.f, -2.f),
                .geometry = &quad.structure,
                .id = 9,
                .mask = 0x2u}});
    }

    Quad quad;
    TopLevelAccelerationStructure scene {Device::shared(), 4};
};
} // namespace

auto tDeviceAnswers = test("RayQueryVulkan/deviceAnswersAndStructuresFollow") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    auto quad = Quad {};
    auto scene = TopLevelAccelerationStructure {device, 2};
    const auto native = !device.usesRayQueryFallback();

    check(device.supportsRayQueries() || !native);
    check(quad.structure.isValid());
    check(scene.isValid());
    check(scene.capacity() == 2);
    check((quad.structure.computeFallback() == nullptr) == native);
    check((quad.structure.gpuAddress() != 0) == native);
};

namespace
{
bool isLavapipeOnNarrowSubgroups()
{
    auto& shared = getVulkanShared();

    if (shared.getProperties().apiVersion < VK_API_VERSION_1_2)
        return false;

    VkPhysicalDeviceDriverProperties driver = {};
    driver.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;

    VkPhysicalDeviceSubgroupProperties subgroup = {};
    subgroup.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
    subgroup.pNext = &driver;

    VkPhysicalDeviceProperties2 all = {};
    all.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    all.pNext = &subgroup;

    vkGetPhysicalDeviceProperties2(shared.getPhysicalDevice(), &all);

    return driver.driverID == VK_DRIVER_ID_MESA_LLVMPIPE
           && subgroup.subgroupSize < 8;
}
} // namespace

auto tLavapipeQuirk =
    test("RayQueryVulkan/lavapipeOnNarrowSubgroupsTakesTheFallback") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    const auto expected =
        isLavapipeOnNarrowSubgroups() && !getEnvFlag("EACP_VK_LAVAPIPE_RAY_QUERIES");
    const auto quirk =
        getVulkanShared().getDriverQuirks().accelerationBuildsAssumeWideSubgroups;

    check(quirk == (expected || getEnvFlag("EACP_VK_QUIRKS")));

    if (quirk)
        check(!device.supportsRayQueries());
};

auto tLibraryRefused =
    test("RayQueryVulkan/traceKernelRefusedWithoutRayQueries") = []
{
    auto& device = Device::shared();

    if (!device.isValid() || device.supportsRayQueries())
        return;

    auto library = device.makeShaderLibrary(traceKernelSource());
    check(!library.isValid());
};

auto tClosestHit = test("RayQueryVulkan/closestHitReportsTheTriangle") = []
{
    if (!hasRayQueries())
        return;

    auto tracer = Tracer {};
    check(tracer.pipeline.isValid());

    auto scene = TwoQuadScene {};
    check(scene.quad.structure.isBuilt());
    check(scene.scene.isBuilt());
    check(scene.scene.size() == 2);

    auto hits = tracer.trace(scene.scene,
                             {downFrom(0.5f, -0.5f, 5.f),
                              downFrom(-0.5f, 0.5f, 5.f, 2.f),
                              downFrom(10.5f, -0.5f, 5.f),
                              downFrom(5.f, 0.f, 5.f)});

    // The first triangle, (0, 1, 2), at a quarter of the way to vertex 2.
    check(hits[0].hit == 1u);
    check(near(hits[0].distance, 5.f));
    check(near(hits[0].u, 0.5f));
    check(near(hits[0].v, 0.25f));
    check(hits[0].primitive == 0u);
    check(hits[0].instance == 7u);
    check(hits[0].geometry == 0u);

    // The second, (0, 2, 3), with t in units of the doubled direction.
    check(hits[1].hit == 1u);
    check(near(hits[1].distance, 2.5f));
    check(near(hits[1].u, 0.25f));
    check(near(hits[1].v, 0.5f));
    check(hits[1].primitive == 1u);
    check(hits[1].instance == 7u);

    // The moved instance, through its transform.
    check(hits[2].hit == 1u);
    check(near(hits[2].distance, 7.f));
    check(near(hits[2].u, 0.5f));
    check(near(hits[2].v, 0.25f));
    check(hits[2].instance == 9u);

    // A miss reports tMax and zeros.
    check(hits[3].hit == 0u);
    check(near(hits[3].distance, 100.f));
};

auto tFacing = test("RayQueryVulkan/counterClockwiseSeenFromTheOriginIsFront") = []
{
    if (!hasRayQueries())
        return;

    auto tracer = Tracer {};
    auto scene = TwoQuadScene {};

    auto hits = tracer.trace(
        scene.scene, {downFrom(0.5f, -0.5f, 5.f), upFrom(0.5f, -0.5f, -5.f)});

    check(hits[0].hit == 1u);
    check(hits[0].front == 1u);
    check(hits[1].hit == 1u);
    check(hits[1].front == 0u);
    check(near(hits[1].distance, 5.f));
};

auto tMasks = test("RayQueryVulkan/maskExcludesInstances") = []
{
    if (!hasRayQueries())
        return;

    auto tracer = Tracer {};
    auto scene = TwoQuadScene {};
    const auto rays =
        Vector<Ray> {downFrom(0.5f, -0.5f, 5.f), downFrom(10.5f, -0.5f, 5.f)};

    auto first = tracer.trace(scene.scene, rays, {.mask = 0x1u});
    check(first[0].hit == 1u);
    check(first[1].hit == 0u);

    auto second = tracer.trace(scene.scene, rays, {.mask = 0x2u});
    check(second[0].hit == 0u);
    check(second[1].hit == 1u);
    check(second[1].instance == 9u);

    auto neither = tracer.trace(scene.scene, rays, {.mask = 0x4u});
    check(neither[0].hit == 0u);
    check(neither[1].hit == 0u);
};

auto tTopLevelRefit = test("RayQueryVulkan/topLevelRefitMovesInstances") = []
{
    if (!hasRayQueries())
        return;

    auto tracer = Tracer {};
    auto quad = Quad {};
    auto scene = TopLevelAccelerationStructure {
        Device::shared(), 2, AccelerationStructureUsage::Refittable};

    build(quad.structure);
    build(scene,
          {{.transform = placedAt(0.f, 0.f, 0.f), .geometry = &quad.structure}});

    const auto rays = Vector<Ray> {downFrom(0.5f, -0.5f, 5.f)};
    check(near(tracer.trace(scene, rays)[0].distance, 5.f));

    refit(scene,
          {{.transform = placedAt(0.f, 0.f, -1.f),
            .geometry = &quad.structure,
            .id = 3}});

    auto hits = tracer.trace(scene, rays);
    check(hits[0].hit == 1u);
    check(near(hits[0].distance, 6.f));
    check(hits[0].instance == 3u);
};

auto tBottomLevelRefit = test("RayQueryVulkan/bottomLevelRefitMovesVertices") = []
{
    if (!hasRayQueries())
        return;

    auto tracer = Tracer {};
    auto quad = Quad {true, AccelerationStructureUsage::Refittable};
    auto scene = TopLevelAccelerationStructure {
        Device::shared(), 1, AccelerationStructureUsage::Refittable};
    const auto instances = {AccelerationStructureInstance {
        .transform = placedAt(0.f, 0.f, 0.f), .geometry = &quad.structure}};

    build(quad.structure);
    build(scene, instances);

    const auto rays = Vector<Ray> {downFrom(0.5f, -0.5f, 5.f)};
    check(near(tracer.trace(scene, rays)[0].distance, 5.f));

    // The same quad, two units lower.
    auto lowered = Vector<float> {};

    for (auto index = 0; index < 12; ++index)
        lowered.add(index % 3 == 2 ? quadPositions[index] - 2.f
                                   : quadPositions[index]);

    quad.positions.update(lowered.data(), (std::int64_t) sizeof(quadPositions));

    auto commands = Device::shared().makeCommandBuffer();
    commands.refit(quad.structure);
    commands.refit(scene, std::span {instances.begin(), instances.size()});
    commands.commit();

    auto hits = tracer.trace(scene, rays);
    check(hits[0].hit == 1u);
    check(near(hits[0].distance, 7.f));
};

// A non-opaque run reaches the candidate loop, which here rejects every first
// triangle: a ray through the first triangle of both instances misses, one
// through the second stops at the nearer instance.
auto tCandidateLoop = test("RayQueryVulkan/candidateLoopRejectsTriangles") = []
{
    if (!hasRayQueries())
        return;

    auto tracer = Tracer {};
    auto quad = Quad {false};
    auto scene = TopLevelAccelerationStructure {Device::shared(), 2};

    build(quad.structure);
    build(scene,
          {{.transform = placedAt(0.f, 0.f, 0.f),
            .geometry = &quad.structure,
            .id = 1},
           {.transform = placedAt(0.f, 0.f, -3.f),
            .geometry = &quad.structure,
            .id = 2}});

    const auto rays =
        Vector<Ray> {downFrom(0.5f, -0.5f, 5.f), downFrom(-0.5f, 0.5f, 5.f)};

    auto accepted = tracer.trace(
        scene, rays, {.rayFlags = noRayFlags, .rejectPrimitive = rejectNothing});
    check(accepted[0].hit == 1u);
    check(accepted[0].instance == 1u);
    check(near(accepted[0].distance, 5.f));

    auto rejected =
        tracer.trace(scene, rays, {.rayFlags = noRayFlags, .rejectPrimitive = 0u});
    check(rejected[0].hit == 0u);
    check(rejected[1].hit == 1u);
    check(rejected[1].primitive == 1u);
    check(rejected[1].instance == 1u);

    // Forced opaque, the loop never sees them and nothing is rejected.
    auto forced = tracer.trace(
        scene, rays, {.rayFlags = opaqueRayFlag, .rejectPrimitive = 0u});
    check(forced[0].hit == 1u);
    check(forced[0].instance == 1u);
};

// Accept-first ends the search at whichever hit is found first: a hit, at one
// of the two planes the ray crosses.
auto tAcceptFirst = test("RayQueryVulkan/acceptFirstHitEndsTheSearch") = []
{
    if (!hasRayQueries())
        return;

    auto tracer = Tracer {};
    auto quad = Quad {};
    auto scene = TopLevelAccelerationStructure {Device::shared(), 2};

    build(quad.structure);
    build(scene,
          {{.transform = placedAt(0.f, 0.f, 0.f),
            .geometry = &quad.structure,
            .id = 1},
           {.transform = placedAt(0.f, 0.f, -3.f),
            .geometry = &quad.structure,
            .id = 2}});

    auto hits =
        tracer.trace(scene,
                     {downFrom(0.5f, -0.5f, 5.f), downFrom(5.f, 0.f, 5.f)},
                     {.rayFlags = opaqueRayFlag | terminateOnFirstHitRayFlag});

    check(hits[0].hit == 1u);
    check(near(hits[0].distance, 5.f) || near(hits[0].distance, 8.f));
    check(hits[1].hit == 0u);
};

// An acceleration-structure slot nothing was bound to holds an empty scene:
// every ray misses, and the kernel still runs.
auto tUnboundSlot = test("RayQueryVulkan/unboundSlotMisses") = []
{
    if (!hasRayQueries())
        return;

    auto tracer = Tracer {};
    auto unbuilt = TopLevelAccelerationStructure {Device::shared(), 1};
    auto hits = tracer.trace(unbuilt, {downFrom(0.5f, -0.5f, 5.f)});

    check(hits[0].hit == 0u);
    check(near(hits[0].distance, 100.f));
};

// A top-level structure built over no instances is valid, built, and missed.
auto tEmptyScene = test("RayQueryVulkan/emptySceneBuildsAndMisses") = []
{
    if (!hasRayQueries())
        return;

    auto tracer = Tracer {};
    auto scene = TopLevelAccelerationStructure {Device::shared(), 1};
    build(scene, {});

    check(scene.isBuilt());
    check(scene.size() == 0);

    auto hits = tracer.trace(scene, {downFrom(0.5f, -0.5f, 5.f)});
    check(hits[0].hit == 0u);
};

namespace
{
const auto traceFragmentGlsl = std::string {R"(#version 460
#extension GL_EXT_ray_query : require

#ifdef EACP_VERTEX
layout(location = 0) in vec2 attr0;

void main()
{
    gl_Position = vec4(attr0, 0.0, 1.0);
}
#endif

#ifdef EACP_FRAGMENT
layout(set = 0, binding = 24) uniform accelerationStructureEXT scene;

layout(location = 0) out vec4 fragColor;

void main()
{
    vec2 place = gl_FragCoord.xy / 40.0 * 4.0 - 2.0;

    rayQueryEXT query;
    rayQueryInitializeEXT(query, scene, gl_RayFlagsOpaqueEXT, 0xff,
                          vec3(place, 5.0), 0.0, vec3(0.0, 0.0, -1.0), 100.0);

    while (rayQueryProceedEXT(query))
    {
    }

    bool hit = rayQueryGetIntersectionTypeEXT(query, true)
               == gl_RayQueryCommittedIntersectionTriangleEXT;

    fragColor = hit ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0);
}
#endif
)"};

ShaderSource traceFragmentSource()
{
    auto source = ShaderSource::glsl(traceFragmentGlsl)
                      .withVertex("main")
                      .withFragment("main");
    source.usesRayQueries = true;
    return source;
}

// The quad seen straight on over a 40-pixel square spanning [-2, 2]: its
// middle half is the quad.
struct TracingView final : GPUView
{
    TracingView()
        : library(Device::shared().makeShaderLibrary(traceFragmentSource()))
        , triangle(Device::shared().makeBuffer(coveringTriangle))
        , pipeline(makePipeline())
    {
        build(quad.structure);
        build(scene,
              {{.transform = placedAt(0.f, 0.f, 0.f), .geometry = &quad.structure}});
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
        auto pass = frame.beginPass({{0.f, 0.f, 1.f, 1.f}});

        pass.setPipeline(pipeline);
        pass.setFragmentAccelerationStructure(scene, 0);
        pass.setVertexBuffer(triangle);
        pass.draw(3);
    }

    static constexpr float coveringTriangle[] = {-1.f, -1.f, 3.f, -1.f, -1.f, 3.f};

    ShaderLibrary library;
    Buffer triangle;
    RenderPipeline pipeline;
    Quad quad;
    TopLevelAccelerationStructure scene {Device::shared(), 1};
};
} // namespace

auto tFragmentTraces = test("RayQueryVulkan/fragmentShaderTraces") = []
{
    if (!hasRayQueries())
        return;

    auto view = TracingView {};
    check(view.pipeline.isValid());

    view.setBounds({0.f, 0.f, 40.f, 40.f});
    auto image = view.renderToImage(1.f);

    check(image.isValid());
    check(isGreen(image.at(20, 20)));
    check(isGreen(image.at(11, 28)));
    check(isRed(image.at(2, 2)));
    check(isRed(image.at(37, 20)));
    check(countPixels(image, isGreen) == 20 * 20);
};
} // namespace RayQueryVulkanTests
