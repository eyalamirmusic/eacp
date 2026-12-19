#pragma once

#include "ShaderValue.h"

#include <functional>

// Traced in a stage's body or a kernel's, never inside a ShaderFunction.
namespace eacp::GPU
{
class TopLevelAccelerationStructure;

// Takes a storage-buffer slot.
struct AccelerationStructure
{
    ShaderGraph* graph = nullptr;
    int slot = -1;
};

// tMin and tMax are in units of the direction's length, which need not be one.
struct RayDescription
{
    Float3 origin;
    Float tMin;
    Float3 direction;
    Float tMax;
};

struct RayQueryOptions
{
    bool acceptFirstHit = false;
    bool cullBackFaces = false;
};

// Barycentrics (u, v) weight the second and third vertices, the first getting
// 1 - u - v.
struct RayQueryCandidate
{
    Float distance;
    Float2 barycentrics;
    UInt primitiveIndex;
    UInt geometryIndex;
    UInt instanceId;
    Bool frontFace;
};

// A miss reads hit false, distance the ray's tMax, the rest zero.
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

// True commits the candidate. Called once while recording; it cannot break or
// continue a loop around it.
using RayQueryCandidateTest = std::function<Bool(const RayQueryCandidate&)>;

// Without a candidate test every triangle counts as opaque.
RayQueryHit traceRay(const AccelerationStructure& scene,
                     const RayDescription& ray,
                     const UInt& mask,
                     RayQueryOptions options = {});
RayQueryHit traceRay(const AccelerationStructure& scene,
                     const RayDescription& ray,
                     unsigned mask,
                     RayQueryOptions options = {});

// Triangles of non-opaque runs go to acceptCandidate.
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
