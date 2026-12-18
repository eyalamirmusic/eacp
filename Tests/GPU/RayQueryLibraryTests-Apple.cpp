#include "Common.h"

#include <eacp/GPU/Codegen/RayQuery.h>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

// The MSL the ray queries emit, compiled by Metal: a closest-hit kernel with a
// candidate test, a shadow kernel, and a fragment stage that traces. Only the
// compile is checked here; what the queries hit needs a built acceleration
// structure. Self-skips without a GPU device.
namespace RayQueryLibraryTests
{
namespace
{
void expectMetalLibraryBuilds(const ShaderGraph& graph)
{
    auto library = Device::shared().makeShaderLibrary(
        buildShader(graph, ShaderBackend::Metal).source);

    check(library.isValid(),
          library.compilationInfo().describe() + "\n---\n" + emitMetal(graph));
}

RayDescription rayFromBuffers(ShaderBuilder& builder,
                              const InputBuffer& origins,
                              const InputBuffer& directions)
{
    auto id = builder.threadId();
    return {origins.read3(id),
            builder.constant(0.001f),
            directions.read3(id),
            builder.constant(100.f)};
}
} // namespace

auto tKernels = test("RayQueryLibrary/kernelsCompile") = []
{
    if (!Device::shared().isValid())
        return;

    auto builder = ShaderBuilder {};
    auto origins = builder.inputBuffer();
    auto directions = builder.inputBuffer();
    auto scene = builder.accelerationStructure();
    auto output = builder.outputBuffer();

    auto test = [](const RayQueryCandidate& candidate) -> Bool
    { return candidate.barycentrics.x() < 0.5f && candidate.frontFace; };

    auto ray = rayFromBuffers(builder, origins, directions);
    auto hit = traceRay(scene, ray, 0xffu, {.cullBackFaces = true}, test);
    auto blocked = traceAnyHit(scene, ray, 1u);

    auto value = select(
        hit.hit,
        hit.distance + hit.barycentrics.y()
            + toFloat(hit.primitiveIndex + hit.geometryIndex + hit.instanceId),
        -1.f);
    builder.write(output, builder.threadId(), select(blocked, value, 0.f));

    expectMetalLibraryBuilds(builder.graph());
};

auto tFragment = test("RayQueryLibrary/fragmentStageCompiles") = []
{
    if (!Device::shared().isValid())
        return;

    auto builder = ShaderBuilder {};
    auto position = builder.vertexInput<Float2>();
    builder.position(float4(position, 0.f, 1.f));

    auto scene = builder.accelerationStructure();
    auto origin = builder.uniform<Float3>();
    auto direction = builder.uniform<Float3>();

    auto ray = RayDescription {
        origin, builder.constant(0.f), direction, builder.constant(10.f)};
    auto hit = traceRay(scene, ray, 0xffu);
    auto lit = select(hit.frontFace, 1.f, 0.5f);

    builder.fragment(float4(hit.barycentrics, hit.distance, lit));

    expectMetalLibraryBuilds(builder.graph());
};
} // namespace RayQueryLibraryTests
