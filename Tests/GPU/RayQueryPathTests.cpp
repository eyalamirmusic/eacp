#include "Common.h"
#include "RayQueryPaths.h"

#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/TestSupport/GPUBuffers.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>

// The two paths a ray query runs on, ray for ray: a scene of many instances
// of two bottom levels (a bumpy grid with an opaque and a non-opaque run, and
// an indexed square beside an unindexed triangle), traced by hundreds of rays
// (thousands nightly) every way a query can be asked (closest hit, the
// candidate loop, acceptFirstHit, back-face culling, traceAnyHit, masks
// varying by ray), then refitted at both levels and traced again.
//
// Every path the device has is checked against a reference walked on the CPU
// over every triangle, so the fallback is checked on every device; where the
// hardware runs too, the two are also checked against each other. A ray that
// grazes an edge two triangles share may be reported on either of them, or by
// one path and not the other, and is allowed for.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace RayQueryPaths;

namespace RayQueryPathTests
{
namespace
{
using Maths::Mat4;
using Maths::Vec3;

// How big a scene is traced: the grid's quads on a side, the instances, the
// rays and how far the instances spread. The small scene still puts both
// bottom levels, every mask bit and both opaque runs in the rays' way.
struct SceneSize
{
    int gridSize;
    int instanceCount;
    int rayCount;
    float sceneRadius;
};

constexpr auto smallScene = SceneSize {2, 12, 256, 7.f};
constexpr auto fullScene = SceneSize {12, 160, 6000, 30.f};

enum class Query
{
    closest,
    candidates,
    firstHit,
    culled,
    anyHit
};

constexpr Query everyQuery[] = {Query::closest,
                                Query::candidates,
                                Query::firstHit,
                                Query::culled,
                                Query::anyHit};

const char* nameOf(Query query)
{
    switch (query)
    {
        case Query::closest:
            return "closest";
        case Query::candidates:
            return "candidates";
        case Query::firstHit:
            return "acceptFirstHit";
        case Query::culled:
            return "cullBackFaces";
        case Query::anyHit:
            return "anyHit";
    }

    return "";
}

// The mask a ray traces with, from its index: every instance on one ray in
// five, one bit of four on the others.
std::uint32_t maskOfRay(std::uint32_t index)
{
    return index % 5u == 0u ? 0xffu : 1u << (index % 4u);
}

// The alpha test both paths and the reference run: a candidate is taken where
// its primitive index and its instance id add up to an even number.
bool acceptsCandidate(std::uint32_t primitive, std::uint32_t instance)
{
    return ((primitive + instance) & 1u) == 0u;
}

struct Hit
{
    float hit;
    float distance;
    float u;
    float v;
    float primitive;
    float geometry;
    float instance;
    float front;
};

static_assert(sizeof(Hit) == 8 * sizeof(float));

struct Ray
{
    float origin[3];
    float tMin;
    float direction[3];
    float tMax;
};

struct PathKernel final : ComputeProgram
{
    explicit PathKernel(Query chosen)
        : query(chosen)
    {
        compile();
    }

    void define() override
    {
        auto i = threadId();
        auto start = rays.read4(i * 2u);
        auto toward = rays.read4(i * 2u + 1u);
        auto ray = RayDescription {start.xyz(), start.w(), toward.xyz(), toward.w()};
        auto mask = select(i % 5u == 0u, unsignedInteger(0xffu), 1u << (i % 4u));

        auto alphaTest = [](const RayQueryCandidate& candidate) -> Bool
        { return ((candidate.primitiveIndex + candidate.instanceId) & 1u) == 0u; };

        if (query == Query::anyHit)
        {
            auto blocked = traceAnyHit(scene, ray, mask, alphaTest);
            write(output, i * 2u, float4(select(blocked, 1.f, 0.f), 0.f, 0.f, 0.f));
            write(output, i * 2u + 1u, float4(constant(0.f), 0.f, 0.f, 0.f));
            return;
        }

        auto options = RayQueryOptions {.acceptFirstHit = query == Query::firstHit,
                                        .cullBackFaces = query == Query::culled};
        auto hit = query == Query::closest
                       ? traceRay(scene, ray, mask, options)
                       : traceRay(scene, ray, mask, options, alphaTest);

        write(output,
              i * 2u,
              float4(select(hit.hit, 1.f, 0.f),
                     hit.distance,
                     hit.barycentrics.x(),
                     hit.barycentrics.y()));
        write(output,
              i * 2u + 1u,
              float4(toFloat(hit.primitiveIndex),
                     toFloat(hit.geometryIndex),
                     toFloat(hit.instanceId),
                     select(hit.frontFace, 1.f, 0.f)));
    }

    Query query;

    Uniform<InputBuffer> rays;
    Uniform<AccelerationStructure> scene;
    Uniform<OutputBuffer> output;

    EACP_SHADER(rays, scene, output)
};

// A deterministic stream of numbers in [0, 1).
struct Numbers
{
    float next()
    {
        state = state * 1664525u + 1013904223u;
        return (float) (state >> 8) / (float) (1u << 24);
    }

    float between(float low, float high) { return low + (high - low) * next(); }

    std::uint32_t state = 12345u;
};

struct Triangle
{
    Vec3 corners[3];
    std::uint32_t primitive = 0;
    std::uint32_t geometry = 0;
    bool opaque = true;
};

// The bumpy grid: gridSize squared quads over [-1, 1]^2, heights from
// `phase`. Its first half of triangles is run 0, opaque; the second run 1,
// not; both are indexed, 32-bit, from one vertex buffer.
struct Grid
{
    Vector<float> verticesAt(float phase) const
    {
        auto vertices = Vector<float> {};

        for (auto y = 0; y <= gridSize; ++y)
            for (auto x = 0; x <= gridSize; ++x)
            {
                auto px = -1.f + 2.f * (float) x / gridSize;
                auto py = -1.f + 2.f * (float) y / gridSize;
                auto height = 0.2f * std::sin(px * 3.f + phase) * std::cos(py * 2.f);

                for (auto value: {px, py, height})
                    vertices.add(value);
            }

        return vertices;
    }

    Vector<std::uint32_t> indices() const
    {
        auto result = Vector<std::uint32_t> {};
        auto at = [this](int x, int y)
        { return (std::uint32_t) (y * (gridSize + 1) + x); };

        for (auto y = 0; y < gridSize; ++y)
            for (auto x = 0; x < gridSize; ++x)
            {
                for (auto corner: {at(x, y), at(x + 1, y), at(x, y + 1)})
                    result.add(corner);

                for (auto corner: {at(x + 1, y), at(x + 1, y + 1), at(x, y + 1)})
                    result.add(corner);
            }

        return result;
    }

    Grid(int quadsOnASide, float phase)
        : gridSize(quadsOnASide)
        , triangleCount(gridSize * gridSize * 2)
        , runTriangles(triangleCount / 2)
        , vertexData(verticesAt(phase))
        , indexData(indices())
        , vertices(Device::shared().makeBuffer(vertexData, BufferUsage::Vertex))
        , indexBuffer(Device::shared().makeBuffer(indexData, BufferUsage::Index))
        , structure(Device::shared(),
                    {run(0, true), run(1, false)},
                    AccelerationStructureUsage::Refittable)
    {
    }

    RayTracingTriangles run(int which, bool opaque) const
    {
        const auto bytes =
            (std::int64_t) (runTriangles * 3 * (int) sizeof(std::uint32_t));
        return {.vertices = BufferRange::of(vertices),
                .vertexCount = (gridSize + 1) * (gridSize + 1),
                .vertexStride = 3 * sizeof(float),
                .indices = {&indexBuffer, which * bytes, bytes},
                .indexCount = runTriangles * 3,
                .indexFormat = IndexFormat::UInt32,
                .opaque = opaque};
    }

    void moveTo(float phase)
    {
        vertexData = verticesAt(phase);
        vertices.update(vertexData.data(),
                        (std::int64_t) vertexData.size()
                            * (std::int64_t) sizeof(float));
    }

    Vector<Triangle> triangles() const
    {
        auto result = Vector<Triangle> {};

        for (auto index = 0; index < triangleCount; ++index)
        {
            auto triangle = Triangle {};

            for (auto corner = 0; corner < 3; ++corner)
            {
                auto vertex = indexData[index * 3 + corner] * 3;
                triangle.corners[corner] = {vertexData[(int) vertex],
                                            vertexData[(int) vertex + 1],
                                            vertexData[(int) vertex + 2]};
            }

            triangle.geometry = index < runTriangles ? 0u : 1u;
            triangle.primitive = (std::uint32_t) (index % runTriangles);
            triangle.opaque = triangle.geometry == 0u;
            result.add(triangle);
        }

        return result;
    }

    int gridSize;
    int triangleCount;
    int runTriangles;
    Vector<float> vertexData;
    Vector<std::uint32_t> indexData;
    Buffer vertices;
    Buffer indexBuffer;
    BottomLevelAccelerationStructure structure;
};

// An indexed 16-bit square, then an unindexed triangle beside it: runs of
// another shape, both opaque.
struct Pair
{
    static constexpr float squareVertices[] = {
        -1.f, -1.f, 0.f, 1.f, -1.f, 0.f, -1.f, 1.f, 0.f, 1.f, 1.f, 0.f};
    static constexpr std::uint16_t squareIndices[] = {0, 1, 2, 1, 3, 2, 0, 0};
    static constexpr float sideTriangle[] = {
        1.5f, -1.f, 0.5f, 3.f, -1.f, 0.5f, 1.5f, 1.f, 0.5f};

    Pair()
        : vertices(Device::shared().makeBuffer(squareVertices))
        , indices(Device::shared().makeBuffer(squareIndices, BufferUsage::Index))
        , side(Device::shared().makeBuffer(sideTriangle))
        , structure(Device::shared(),
                    {{.vertices = BufferRange::of(vertices),
                      .vertexCount = 4,
                      .vertexStride = 3 * sizeof(float),
                      .indices = BufferRange::of(indices),
                      .indexCount = 6,
                      .indexFormat = IndexFormat::UInt16},
                     {.vertices = BufferRange::of(side), .vertexCount = 3}})
    {
    }

    static Vector<Triangle> triangles()
    {
        auto corner = [](const float* data, int index)
        { return Vec3 {data[index * 3], data[index * 3 + 1], data[index * 3 + 2]}; };

        auto result = Vector<Triangle> {};

        for (auto index = 0; index < 2; ++index)
            result.add({{corner(squareVertices, squareIndices[index * 3]),
                         corner(squareVertices, squareIndices[index * 3 + 1]),
                         corner(squareVertices, squareIndices[index * 3 + 2])},
                        (std::uint32_t) index,
                        0u,
                        true});

        result.add({{corner(sideTriangle, 0),
                     corner(sideTriangle, 1),
                     corner(sideTriangle, 2)},
                    0u,
                    1u,
                    true});
        return result;
    }

    Buffer vertices;
    Buffer indices;
    Buffer side;
    BottomLevelAccelerationStructure structure;
};

Mat4 placementOf(Numbers& numbers, float sceneRadius)
{
    auto offset = Vec3 {numbers.between(-sceneRadius, sceneRadius),
                        numbers.between(-sceneRadius, sceneRadius),
                        numbers.between(-sceneRadius, sceneRadius)};

    return Mat4::translation(offset) * Mat4::rotationZ(numbers.between(0.f, 6.28f))
           * Mat4::rotationX(numbers.between(0.f, 6.28f))
           * Mat4::scale(numbers.between(1.f, 4.f));
}

struct Scene
{
    explicit Scene(const SceneSize& sizeToTrace)
        : size(sizeToTrace)
        , grid(size.gridSize, 0.f)
        , structure(Device::shared(),
                    size.instanceCount,
                    AccelerationStructureUsage::Refittable)
    {
        auto numbers = Numbers {};

        for (auto index = 0; index < size.instanceCount; ++index)
        {
            const auto onGrid = index % 3 != 0;
            instances.add({.transform = placementOf(numbers, size.sceneRadius),
                           .geometry = onGrid ? &grid.structure : &pair.structure,
                           .id = (std::uint32_t) (index * 37 + 1) & 0xffffffu,
                           .mask = 1u << (index % 4)});
        }
    }

    void build(CommandBuffer& commands)
    {
        commands.build(grid.structure);
        commands.build(pair.structure);
        commands.build(structure, instances);
    }

    // The grid's vertices and every instance moved, and both levels refitted.
    void moveAndRefit(CommandBuffer& commands)
    {
        grid.moveTo(1.3f);

        auto numbers = Numbers {.state = 777u};

        for (auto& instance: instances)
            instance.transform = placementOf(numbers, size.sceneRadius);

        commands.refit(grid.structure);
        commands.refit(structure, instances);
    }

    SceneSize size;
    Grid grid;
    Pair pair;
    TopLevelAccelerationStructure structure;
    Vector<AccelerationStructureInstance> instances;
};

Vector<Ray> raysThrough(const SceneSize& size, std::uint32_t seed)
{
    auto numbers = Numbers {.state = seed};
    auto rays = Vector<Ray> {};
    const auto sceneRadius = size.sceneRadius;

    for (auto index = 0; index < size.rayCount; ++index)
    {
        auto origin = Vec3 {numbers.between(-1.f, 1.f),
                            numbers.between(-1.f, 1.f),
                            numbers.between(-1.f, 1.f)}
                      * (sceneRadius * 1.5f);
        auto target = Vec3 {numbers.between(-1.f, 1.f),
                            numbers.between(-1.f, 1.f),
                            numbers.between(-1.f, 1.f)}
                      * sceneRadius;
        auto direction = target - origin;
        auto tMax = index % 7 == 0 ? 0.5f : 4.f;

        rays.add({{origin.x, origin.y, origin.z},
                  0.01f,
                  {direction.x, direction.y, direction.z},
                  tMax});
    }

    return rays;
}

// What one path reports for every ray, and how long the dispatch took on the
// GPU's clock, as near as a wall clock around a committed command buffer
// gets.
struct Traced
{
    Vector<Hit> hits;
    double milliseconds = 0.0;
};

Traced trace(PathKernel& kernel, const Buffer& rays, Scene& scene)
{
    const auto rayCount = scene.size.rayCount;
    auto output = outputBuffer<Hit>(rayCount);
    kernel.rays = rays;
    kernel.scene = scene.structure;
    kernel.output = output;

    auto commands = Device::shared().makeCommandBuffer();

    {
        auto pass = commands.beginCompute();
        pass.dispatch(kernel, rayCount);
    }

    const auto started = std::chrono::steady_clock::now();
    commands.commit();
    const auto elapsed = std::chrono::steady_clock::now() - started;

    return {readBack<Hit>(output, rayCount),
            std::chrono::duration<double, std::milli>(elapsed).count()};
}

// How near a triangle's border barycentrics may come before a ray counts as
// grazing it, where one path may report the triangle beside it, or nothing.
constexpr auto edgeReach = 2.0e-3f;

struct Crossing
{
    float u;
    float v;
    float t;
    bool front;
};

// Where a ray meets a triangle's plane, in barycentrics whether inside the
// triangle or not; nothing where the ray runs along the plane.
std::optional<Crossing>
    crossingOf(const Triangle& triangle, const Vec3& origin, const Vec3& direction)
{
    const auto& v0 = triangle.corners[0];
    auto edge1 = triangle.corners[1] - v0;
    auto edge2 = triangle.corners[2] - v0;
    auto p = cross(direction, edge2);
    auto determinant = dot(edge1, p);

    if (determinant == 0.f)
        return std::nullopt;

    auto inverse = 1.f / determinant;
    auto s = origin - v0;
    auto q = cross(s, edge1);

    return Crossing {dot(s, p) * inverse,
                     dot(direction, q) * inverse,
                     dot(edge2, q) * inverse,
                     determinant > 0.f};
}

float nearestBorder(const Crossing& crossing)
{
    return std::min({crossing.u, crossing.v, 1.f - crossing.u - crossing.v});
}

// Whether a query takes a triangle the ray crosses: culling and the alpha
// test as both paths run them.
bool takes(const Triangle& triangle,
           std::uint32_t instance,
           const Crossing& crossing,
           Query query)
{
    if (query == Query::culled && !crossing.front)
        return false;

    if (query != Query::closest && !triangle.opaque)
        return acceptsCandidate(triangle.primitive, instance);

    return true;
}

// What a ray crosses, within its range, of the triangles a query takes: one
// well inside its border, or only ones it grazes.
struct Crossings
{
    bool inside = false;
    bool grazed = false;
};

// The reference: every triangle of every instance whose mask the ray's
// shares, in object space, with the walk's own tests.
struct Reference
{
    struct Placed
    {
        Mat4 worldToObject;
        const Vector<Triangle>* triangles;
        std::uint32_t id;
        std::uint32_t mask;
    };

    Reference(const Scene& scene,
              const Vector<Triangle>& gridTriangles,
              const Vector<Triangle>& pairTriangles)
    {
        for (const auto& instance: scene.instances)
            placed.add({instance.transform.inverted(),
                        instance.geometry == &scene.grid.structure ? &gridTriangles
                                                                   : &pairTriangles,
                        instance.id,
                        instance.mask});
    }

    Hit trace(const Ray& ray, std::uint32_t mask, Query query) const
    {
        auto best = Hit {0.f, ray.tMax, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};

        visitCrossings(
            ray,
            mask,
            best.distance,
            [&](const Triangle& triangle, std::uint32_t id, const Crossing& crossing)
            {
                if (nearestBorder(crossing) < 0.f || crossing.t > best.distance
                    || !takes(triangle, id, crossing, query))
                    return;

                best = {1.f,
                        crossing.t,
                        crossing.u,
                        crossing.v,
                        (float) triangle.primitive,
                        (float) triangle.geometry,
                        (float) id,
                        crossing.front ? 1.f : 0.f};
            });

        return best;
    }

    Crossings crossings(const Ray& ray, std::uint32_t mask, Query query) const
    {
        auto found = Crossings {};

        visitCrossings(
            ray,
            mask,
            ray.tMax,
            [&](const Triangle& triangle, std::uint32_t id, const Crossing& crossing)
            {
                const auto border = nearestBorder(crossing);

                if (border <= -edgeReach || crossing.t > ray.tMax
                    || !takes(triangle, id, crossing, query))
                    return;

                if (border >= edgeReach)
                    found.inside = true;
                else
                    found.grazed = true;
            });

        return found;
    }

    // Every triangle's crossing past tMin, of every instance the mask lets
    // through whose bounds the ray reaches before the limit, which the visit
    // may shorten.
    template <typename Visit>
    void visitCrossings(const Ray& ray,
                        std::uint32_t mask,
                        const float& limit,
                        Visit&& visit) const
    {
        auto origin = Vec3 {ray.origin[0], ray.origin[1], ray.origin[2]};
        auto direction = Vec3 {ray.direction[0], ray.direction[1], ray.direction[2]};

        for (const auto& instance: placed)
        {
            if ((instance.mask & mask) == 0u)
                continue;

            auto localOrigin = transformPoint(instance.worldToObject, origin);
            auto localDirection =
                transformDirection(instance.worldToObject, direction);

            if (!meetsBounds(localOrigin, localDirection, ray.tMin, limit))
                continue;

            for (const auto& triangle: *instance.triangles)
            {
                auto crossing = crossingOf(triangle, localOrigin, localDirection);

                if (crossing && crossing->t >= ray.tMin)
                    visit(triangle, instance.id, *crossing);
            }
        }
    }

    // Whether the ray can reach the box every bottom level here lies in, with
    // room to spare: only to skip instances it cannot hit.
    static bool
        meetsBounds(const Vec3& origin, const Vec3& direction, float from, float to)
    {
        constexpr auto low = -3.5f;
        constexpr auto high = 3.5f;
        const float start[] = {origin.x, origin.y, origin.z};
        const float step[] = {direction.x, direction.y, direction.z};

        for (auto axis = 0; axis < 3; ++axis)
        {
            if (step[axis] == 0.f)
            {
                if (start[axis] < low || start[axis] > high)
                    return false;

                continue;
            }

            auto t0 = (low - start[axis]) / step[axis];
            auto t1 = (high - start[axis]) / step[axis];
            from = std::max(from, std::min(t0, t1));
            to = std::min(to, std::max(t0, t1));
        }

        return from <= to * 1.001f + 1.0e-4f;
    }

    Vector<Placed> placed;
};

bool near(float a, float b)
{
    return std::abs(a - b) <= 1.0e-3f * std::max(1.f, std::abs(b));
}

bool sameHit(const Hit& a, const Hit& b)
{
    return a.hit == b.hit && near(a.distance, b.distance)
           && a.primitive == b.primitive && a.geometry == b.geometry
           && a.instance == b.instance && a.front == b.front
           && std::abs(a.u - b.u) < 2.0e-3f && std::abs(a.v - b.v) < 2.0e-3f;
}

// Where a ray grazes an edge or a corner: barycentrics within reach of the
// triangle's border, where one path may report the triangle beside it, or
// nothing.
bool grazes(const Hit& hit)
{
    return hit.hit == 1.f
           && (hit.u < edgeReach || hit.v < edgeReach
               || 1.f - hit.u - hit.v < edgeReach);
}

bool asksOnlyWhether(Query query)
{
    return query == Query::anyHit || query == Query::firstHit;
}

struct Tally
{
    int compared = 0;
    int matched = 0;
    int onAnEdge = 0;
    int differing = 0;
    std::string firstDifference;
};

// Two reports of the same rays: equal, or apart only where a ray grazes an
// edge (the same distance on another triangle, or a hit one side calls a
// miss at an edge). Where only whether something was hit is asked - an any
// hit, or the first hit accepted - only that is compared, and a difference
// is allowed only where the reference finds the ray grazing a triangle the
// query takes and inside none: an any hit reports no barycentrics to tell.
Tally compare(const Vector<Hit>& got,
              const Vector<Hit>& expected,
              Query query,
              const Vector<Ray>& rays,
              const Vector<Crossings>& crossings)
{
    auto tally = Tally {};
    const auto onlyWhether = asksOnlyWhether(query);

    for (auto index = 0; index < (int) rays.size(); ++index)
    {
        const auto& a = got[index];
        const auto& b = expected[index];
        ++tally.compared;

        if (onlyWhether ? a.hit == b.hit : sameHit(a, b))
        {
            ++tally.matched;
            continue;
        }

        const auto bothHitThere =
            a.hit == 1.f && b.hit == 1.f && near(a.distance, b.distance);
        const auto edge = (bothHitThere && (grazes(a) || grazes(b)))
                          || (a.hit != b.hit && (grazes(a) || grazes(b)));

        if (edge && !onlyWhether)
        {
            ++tally.onAnEdge;
            continue;
        }

        if (onlyWhether && crossings[index].grazed && !crossings[index].inside)
        {
            ++tally.onAnEdge;
            continue;
        }

        ++tally.differing;

        if (tally.firstDifference.empty())
        {
            const auto& ray = rays[index];
            tally.firstDifference = Strings::format(
                "ray {} ({} {} {}) -> ({} {} {}) tMax {}: got hit {} t {} uv ({} {}) "
                "prim {} geom {} inst {} front {}; expected hit {} t {} uv ({} {}) "
                "prim {} geom {} inst {} front {}",
                index,
                ray.origin[0],
                ray.origin[1],
                ray.origin[2],
                ray.direction[0],
                ray.direction[1],
                ray.direction[2],
                ray.tMax,
                a.hit,
                a.distance,
                a.u,
                a.v,
                a.primitive,
                a.geometry,
                a.instance,
                a.front,
                b.hit,
                b.distance,
                b.u,
                b.v,
                b.primitive,
                b.geometry,
                b.instance,
                b.front);
        }
    }

    return tally;
}

void expectAgreement(
    const Tally& tally,
    const char* what,
    Query query,
    const std::source_location& location = std::source_location::current())
{
    LOG("RayQueryPath: ",
        what,
        " ",
        nameOf(query),
        ": ",
        tally.matched,
        " of ",
        tally.compared,
        " match, ",
        tally.onAnEdge,
        " on an edge, ",
        tally.differing,
        " differ");

    check(tally.differing == 0,
          Strings::format("{} {}: {}", what, nameOf(query), tally.firstDifference),
          location);
    check(
        tally.onAnEdge * 200 <= tally.compared,
        Strings::format("{} {}: {} edge cases", what, nameOf(query), tally.onAnEdge),
        location);
}

// Every query on one path, before and after the refit, as the reference
// sees each.
struct PathResults
{
    Vector<Vector<Hit>> built;
    Vector<Vector<Hit>> refitted;
    Vector<Vector<Crossings>> builtCrossings;
    Vector<Vector<Crossings>> refittedCrossings;
    int hitCount = 0;
};

std::optional<PathResults>
    runPath(bool fallback, const SceneSize& size, const Vector<Ray>& rays)
{
    auto path = ScopedRayQueryPath {fallback};
    auto scene = Scene {size};
    const auto rayCount = size.rayCount;
    auto rayBuffer = storageBufferOf(rays);

    if (fallback)
        check(scene.structure.computeFallback() != nullptr);

    auto kernels = OwnedVector<PathKernel> {};

    for (auto query: everyQuery)
    {
        auto& kernel = kernels.createNew(query);
        kernel.prepare();
        check(kernel.isValid());
        check(kernel.usesRayQueryFallback() == fallback);

        if (!kernel.isValid())
            return std::nullopt;
    }

    {
        auto commands = Device::shared().makeCommandBuffer();
        scene.build(commands);
        commands.commit();
    }

    auto results = PathResults {};
    const auto gridBefore = scene.grid.triangles();
    const auto pairTriangles = Pair::triangles();
    const auto before = Reference {scene, gridBefore, pairTriangles};

    auto traceEvery = [&](const Reference& reference,
                          Vector<Vector<Hit>>& into,
                          Vector<Vector<Crossings>>& crossingsInto)
    {
        for (auto index = 0; index < (int) kernels.size(); ++index)
        {
            auto& kernel = *kernels[index];
            auto traced = trace(kernel, rayBuffer, scene);

            auto expected = Vector<Hit> {};
            auto crossings = Vector<Crossings> {};

            for (auto ray = 0; ray < rayCount; ++ray)
            {
                const auto mask = maskOfRay((std::uint32_t) ray);
                expected.add(reference.trace(rays[ray], mask, kernel.query));

                if (asksOnlyWhether(kernel.query))
                    crossings.add(
                        reference.crossings(rays[ray], mask, kernel.query));
            }

            expectAgreement(
                compare(traced.hits, expected, kernel.query, rays, crossings),
                fallback ? "fallback vs reference" : "hardware vs reference",
                kernel.query);

            if (kernel.query == Query::closest)
            {
                for (const auto& hit: traced.hits)
                    results.hitCount += hit.hit == 1.f ? 1 : 0;

                LOG("RayQueryPath: ",
                    fallback ? "fallback" : "hardware",
                    " traced ",
                    rayCount,
                    " closest-hit rays over ",
                    size.instanceCount,
                    " instances in ",
                    traced.milliseconds,
                    " ms (dispatch and wait)");
            }

            into.add(std::move(traced.hits));
            crossingsInto.add(std::move(crossings));
        }
    };

    traceEvery(before, results.built, results.builtCrossings);
    LOG("RayQueryPath: ",
        results.hitCount,
        " of ",
        rayCount,
        " closest-hit rays hit");

    {
        auto commands = Device::shared().makeCommandBuffer();
        scene.moveAndRefit(commands);
        commands.commit();
    }

    const auto gridAfter = scene.grid.triangles();
    const auto after = Reference {scene, gridAfter, pairTriangles};
    traceEvery(after, results.refitted, results.refittedCrossings);

    return results;
}
} // namespace

// The fallback against the reference on every device, and the hardware too
// where there is one; then the two paths against each other.
void expectBothPathsAgree(const SceneSize& size)
{
    if (!Device::shared().isValid())
        return;

    const auto rays = raysThrough(size, 99u);

    auto hardware = std::optional<PathResults> {};

    {
        auto compiler = RayQueryCompiler {};

        if (hardwarePathRuns(compiler))
            hardware = runPath(false, size, rays);
        else
            LOG("RayQueryPath: no hardware ray queries here (or the fallback is "
                "forced); the fallback is checked against the reference alone");
    }

    const auto fallback = runPath(true, size, rays);
    check(fallback.has_value());

    if (fallback)
        check(fallback->hitCount > size.rayCount / 20,
              Strings::format("only {} rays hit", fallback->hitCount));

    if (!hardware || !fallback)
        return;

    for (auto index = 0; index < (int) std::size(everyQuery); ++index)
    {
        const auto query = everyQuery[index];
        expectAgreement(compare(fallback->built[index],
                                hardware->built[index],
                                query,
                                rays,
                                fallback->builtCrossings[index]),
                        "fallback vs hardware, built",
                        query);
        expectAgreement(compare(fallback->refitted[index],
                                hardware->refitted[index],
                                query,
                                rays,
                                fallback->refittedCrossings[index]),
                        "fallback vs hardware, refitted",
                        query);
    }
}

auto tPaths = test("RayQueryPath/bothPathsAgreeRayForRay") = []
{ expectBothPathsAgree(smallScene); };

// Nightly: thousands of rays through a crowded scene of a finely divided
// grid, where edges shared by triangles are grazed far more often.
auto tFullPaths = test("RayQueryPathFull/bothPathsAgreeRayForRay") = []
{ expectBothPathsAgree(fullScene); };
} // namespace RayQueryPathTests
