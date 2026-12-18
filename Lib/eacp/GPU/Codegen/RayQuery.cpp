#include "RayQuery.h"

#include <cassert>

namespace eacp::GPU
{
namespace
{
template <typename Handle>
Handle rayQueryHandleOf(ShaderGraph& graph, int node)
{
    auto handle = Handle {};
    handle.graph = &graph;
    handle.node = node;
    return handle;
}

// Read once, where it stands, into a variable: what the rest of the graph
// reads is that variable, so nothing moves a query's read away from it.
template <typename Handle>
Handle captureRayQueryValue(ShaderGraph& graph, int value)
{
    auto variable = graph.addVariable(graph.expr(value).type, value);
    return rayQueryHandleOf<Handle>(graph, graph.addVarRead(variable));
}

template <typename Handle>
Handle captureCandidateField(ShaderGraph& graph, int query, RayQueryField field)
{
    return captureRayQueryValue<Handle>(graph,
                                        graph.addRayQueryField(query, field, true));
}

// A committed field is undefined on a miss on every backend, so the miss's
// own value is selected in its place.
template <typename Handle>
Handle captureCommittedField(
    ShaderGraph& graph, int query, RayQueryField field, int hit, int missValue)
{
    auto read = graph.addRayQueryField(query, field, false);
    auto chosen = graph.addSelect(rayQueryFieldType(field), hit, read, missValue);
    return captureRayQueryValue<Handle>(graph, chosen);
}

RayQueryCandidate captureCandidate(ShaderGraph& graph, int query)
{
    auto candidate = RayQueryCandidate {};
    candidate.distance =
        captureCandidateField<Float>(graph, query, RayQueryField::Distance);
    candidate.barycentrics =
        captureCandidateField<Float2>(graph, query, RayQueryField::Barycentrics);
    candidate.primitiveIndex =
        captureCandidateField<UInt>(graph, query, RayQueryField::PrimitiveIndex);
    candidate.geometryIndex =
        captureCandidateField<UInt>(graph, query, RayQueryField::GeometryIndex);
    candidate.instanceId =
        captureCandidateField<UInt>(graph, query, RayQueryField::InstanceId);
    candidate.frontFace =
        captureCandidateField<Bool>(graph, query, RayQueryField::FrontFace);
    return candidate;
}

void recordCandidateLoop(ShaderGraph& graph,
                         int query,
                         const RayQueryCandidateTest& acceptCandidate)
{
    graph.beginRayQueryCandidates(query);

    auto accepted = acceptCandidate(captureCandidate(graph, query));

    assert(accepted.graph == &graph
           && "eacp: a candidate test returns a Bool of the shader it traces in");

    auto commit = graph.pushBlock();
    graph.addRayQueryCommit(query);
    graph.popBlock();
    graph.addIf(accepted.node, commit, -1);

    graph.endRayQueryCandidates();
}

// The miss's distance reads tMax after the query, and a candidate test may
// have assigned what tMax was computed from, so one that is not pure is
// captured before the query starts.
int captureBeforeQuery(ShaderGraph& graph, int node)
{
    if (graph.isPure(node))
        return node;

    auto variable = graph.addVariable(graph.expr(node).type, node);
    return graph.addVarRead(variable);
}

struct TracedQuery
{
    ShaderGraph& graph;
    int query = -1;
    int tMax = -1;
};

TracedQuery recordQuery(const AccelerationStructure& scene,
                        const RayDescription& ray,
                        int mask,
                        RayQueryOptions options,
                        const RayQueryCandidateTest* acceptCandidate)
{
    assert(scene.graph != nullptr
           && "eacp: a ray query traces a Uniform<AccelerationStructure> "
              "member of the shader it is recorded in");
    assert(ray.origin.graph == scene.graph && ray.direction.graph == scene.graph
           && ray.tMin.graph == scene.graph && ray.tMax.graph == scene.graph
           && "eacp: a ray's origin, direction, tMin and tMax are values of the "
              "shader that traces it");

    auto& graph = *scene.graph;
    auto tMax = captureBeforeQuery(graph, ray.tMax.node);

    auto declaration = RayQueryDeclaration {};
    declaration.accelerationStructure = scene.slot;
    declaration.acceptFirstHit = options.acceptFirstHit;
    declaration.cullBackFaces = options.cullBackFaces;
    auto query = graph.declareRayQuery(declaration);

    if (acceptCandidate != nullptr)
        recordCandidateLoop(graph, query, *acceptCandidate);

    graph.addRayQuery(
        query, {ray.origin.node, ray.direction.node, ray.tMin.node, tMax, mask});

    return {graph, query, tMax};
}

Bool captureHit(const TracedQuery& traced)
{
    return captureRayQueryValue<Bool>(
        traced.graph,
        traced.graph.addRayQueryField(traced.query, RayQueryField::Hit, false));
}

RayQueryHit captureHitRecord(const TracedQuery& traced)
{
    auto& graph = traced.graph;
    auto query = traced.query;

    auto record = RayQueryHit {};
    record.hit = captureHit(traced);

    auto hit = record.hit.node;
    auto zero = graph.addUIntConstant(0u);

    record.distance = captureCommittedField<Float>(
        graph, query, RayQueryField::Distance, hit, traced.tMax);
    record.barycentrics =
        captureCommittedField<Float2>(graph,
                                      query,
                                      RayQueryField::Barycentrics,
                                      hit,
                                      graph.addZero(ValueType::Float2));
    record.primitiveIndex = captureCommittedField<UInt>(
        graph, query, RayQueryField::PrimitiveIndex, hit, zero);
    record.geometryIndex = captureCommittedField<UInt>(
        graph, query, RayQueryField::GeometryIndex, hit, zero);
    record.instanceId = captureCommittedField<UInt>(
        graph, query, RayQueryField::InstanceId, hit, zero);
    record.frontFace = captureCommittedField<Bool>(
        graph, query, RayQueryField::FrontFace, hit, graph.addBoolConstant(false));
    return record;
}

int maskNode(const AccelerationStructure& scene, unsigned mask)
{
    assert(scene.graph != nullptr
           && "eacp: a ray query traces a Uniform<AccelerationStructure> "
              "member of the shader it is recorded in");

    return scene.graph->addUIntConstant(mask);
}

constexpr auto anyHitOptions = RayQueryOptions {.acceptFirstHit = true};
} // namespace

RayQueryHit traceRay(const AccelerationStructure& scene,
                     const RayDescription& ray,
                     const UInt& mask,
                     RayQueryOptions options)
{
    return captureHitRecord(recordQuery(scene, ray, mask.node, options, nullptr));
}

RayQueryHit traceRay(const AccelerationStructure& scene,
                     const RayDescription& ray,
                     unsigned mask,
                     RayQueryOptions options)
{
    return captureHitRecord(
        recordQuery(scene, ray, maskNode(scene, mask), options, nullptr));
}

RayQueryHit traceRay(const AccelerationStructure& scene,
                     const RayDescription& ray,
                     const UInt& mask,
                     RayQueryOptions options,
                     const RayQueryCandidateTest& acceptCandidate)
{
    return captureHitRecord(
        recordQuery(scene, ray, mask.node, options, &acceptCandidate));
}

RayQueryHit traceRay(const AccelerationStructure& scene,
                     const RayDescription& ray,
                     unsigned mask,
                     RayQueryOptions options,
                     const RayQueryCandidateTest& acceptCandidate)
{
    return captureHitRecord(
        recordQuery(scene, ray, maskNode(scene, mask), options, &acceptCandidate));
}

Bool traceAnyHit(const AccelerationStructure& scene,
                 const RayDescription& ray,
                 const UInt& mask)
{
    return captureHit(recordQuery(scene, ray, mask.node, anyHitOptions, nullptr));
}

Bool traceAnyHit(const AccelerationStructure& scene,
                 const RayDescription& ray,
                 unsigned mask)
{
    return captureHit(
        recordQuery(scene, ray, maskNode(scene, mask), anyHitOptions, nullptr));
}

Bool traceAnyHit(const AccelerationStructure& scene,
                 const RayDescription& ray,
                 const UInt& mask,
                 const RayQueryCandidateTest& acceptCandidate)
{
    return captureHit(
        recordQuery(scene, ray, mask.node, anyHitOptions, &acceptCandidate));
}

Bool traceAnyHit(const AccelerationStructure& scene,
                 const RayDescription& ray,
                 unsigned mask,
                 const RayQueryCandidateTest& acceptCandidate)
{
    return captureHit(recordQuery(
        scene, ray, maskNode(scene, mask), anyHitOptions, &acceptCandidate));
}
} // namespace eacp::GPU
