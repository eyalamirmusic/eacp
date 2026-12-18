#pragma once

#include "ShaderValue.h"

#include <functional>

// Hardware ray queries: a shader traces a ray against the scene a
// TopLevelAccelerationStructure holds (RayTracing/AccelerationStructure.h)
// and reads back the closest hit, or only whether anything was hit. Each
// traceRay is one inline query - MSL's intersection_query, HLSL's RayQuery
// (Shader Model 6.5), GLSL's rayQueryEXT - in a kernel, a fragment stage or
// a vertex stage, wherever statements are recorded:
//
//     Uniform<AccelerationStructure> scene;
//     Uniform<OutputBuffer> shade;
//
//     void define() override
//     {
//         auto ray = RayDescription {origin, constant(0.001f), direction,
//                                    constant(100.f)};
//         auto hit = traceRay(scene, ray, 0xffu);
//         write(shade, threadId(), select(hit.hit, hit.distance, -1.f));
//     }
//     ...
//     kernel.scene = tlas;
//
// The member takes a storage-buffer slot, from the counter buffers take
// theirs from, and binds through ComputePass::setAccelerationStructure or
// RenderPass::setVertexAccelerationStructure /
// setFragmentAccelerationStructure at it, which the program's bind walk does.
//
// Triangles whose vertices run counter-clockwise, seen from the ray's origin
// in object space, are front-facing - eacp's and glTF's winding - on every
// backend. A miss reads hit false, distance tMax and every other field zero.
//
// Every device traces. Where Device::usesRayQueryFallback() is true - no
// hardware ray queries (WebGPU among them), on D3D12 no DXC loaded and no
// precompiled DXIL, or the fallback forced with Device::setRayQueryFallback or
// EACP_RAY_QUERY_FALLBACK - prepare() compiles
// the program with its queries lowered to a walk of the compute fallback's
// records (ShaderGraph::withRayQueriesLowered, RayQueryFallbackLayout.h), read
// from a storage buffer at the scene's slot, and the structures are built by
// compute kernels: the same hits, from the same shader. WebGPU's WGSL is only
// ever that form, and the CPU executor runs it too.
// Traced in a stage's body or a kernel's, never inside a ShaderFunction.
namespace eacp::GPU
{
class TopLevelAccelerationStructure;

// The scene a ray query traces: a Uniform<AccelerationStructure> member, its
// slot one of the storage buffers'.
struct AccelerationStructure
{
    ShaderGraph* graph = nullptr;
    int slot = -1;
};

// A ray from origin along direction, hitting what lies between tMin and tMax
// in units of the direction's length - which need not be one.
struct RayDescription
{
    Float3 origin;
    Float tMin;
    Float3 direction;
    Float tMax;
};

struct RayQueryOptions
{
    // The first hit the search commits ends it: a shadow ray's question,
    // which needs no closest hit.
    bool acceptFirstHit = false;

    // Back-facing triangles, clockwise from the ray's origin, are passed
    // through as if they were not there.
    bool cullBackFaces = false;
};

// The triangle a candidate loop is deciding: one the ray crosses whose run
// (RayTracingTriangles::opaque) is not opaque. Barycentrics (u, v) weight its
// second and third vertices, the first getting 1 - u - v; distance is the ray
// parameter t; primitiveIndex counts triangles within its run, geometryIndex
// runs within its bottom-level structure, and instanceId is the
// AccelerationStructureInstance::id of the instance it belongs to.
struct RayQueryCandidate
{
    Float distance;
    Float2 barycentrics;
    UInt primitiveIndex;
    UInt geometryIndex;
    UInt instanceId;
    Bool frontFace;
};

// The closest hit the search committed, or a miss: hit false, distance the
// ray's tMax, the rest zero. The fields read as a candidate's do.
struct RayQueryHit
{
    Bool hit;
    Float distance;
    Float2 barycentrics;
    UInt primitiveIndex;
    UInt geometryIndex;
    UInt instanceId;
    Bool frontFace;
};

// Decides one candidate: true commits it, which is the alpha test. Called once
// while the query is recorded, and run for every non-opaque candidate the
// traversal meets. It may read and assign variables, sample textures and read
// buffers; it cannot break or continue a loop around it.
using RayQueryCandidateTest = std::function<Bool(const RayQueryCandidate&)>;

// The closest hit along the ray among the instances whose mask shares a bit
// with `mask` (AccelerationStructureInstance::mask). Without a candidate test
// every triangle counts as opaque, whatever its run says.
RayQueryHit traceRay(const AccelerationStructure& scene,
                     const RayDescription& ray,
                     const UInt& mask,
                     RayQueryOptions options = {});
RayQueryHit traceRay(const AccelerationStructure& scene,
                     const RayDescription& ray,
                     unsigned mask,
                     RayQueryOptions options = {});

// The same, with a candidate loop: opaque triangles are committed as the
// search meets them, and every other one is handed to acceptCandidate.
RayQueryHit traceRay(const AccelerationStructure& scene,
                     const RayDescription& ray,
                     const UInt& mask,
                     RayQueryOptions options,
                     const RayQueryCandidateTest& acceptCandidate);
RayQueryHit traceRay(const AccelerationStructure& scene,
                     const RayDescription& ray,
                     unsigned mask,
                     RayQueryOptions options,
                     const RayQueryCandidateTest& acceptCandidate);

// A shadow ray: whether anything lies along the ray, with acceptFirstHit set
// so the first committed triangle ends the search.
Bool traceAnyHit(const AccelerationStructure& scene,
                 const RayDescription& ray,
                 const UInt& mask);
Bool traceAnyHit(const AccelerationStructure& scene,
                 const RayDescription& ray,
                 unsigned mask);
Bool traceAnyHit(const AccelerationStructure& scene,
                 const RayDescription& ray,
                 const UInt& mask,
                 const RayQueryCandidateTest& acceptCandidate);
Bool traceAnyHit(const AccelerationStructure& scene,
                 const RayDescription& ray,
                 unsigned mask,
                 const RayQueryCandidateTest& acceptCandidate);
} // namespace eacp::GPU
