#include "AccelerationStructure.h"
#include "AccelerationStructureRecorder.h"
#include "ComputeAccelerationStructure.h"

#include <eacp/Core/Utils/Logging.h>

#include <algorithm>

namespace eacp::GPU
{
namespace
{
std::int64_t indexBytes(IndexFormat format)
{
    return format == IndexFormat::UInt16 ? 2 : 4;
}

bool fitsBuffers(const RayTracingTriangles& run)
{
    if (!run.vertices.isValid() || run.vertexCount < 3 || run.vertexStride < 12)
        return false;

    auto vertexBytes = (std::int64_t) (run.vertexCount - 1) * run.vertexStride + 12;

    if (vertexBytes > run.vertices.bytes)
        return false;

    if (!run.indices.isValid())
        return run.vertexCount % 3 == 0;

    return run.indexCount >= 3 && run.indexCount % 3 == 0
           && run.indexCount * indexBytes(run.indexFormat) <= run.indices.bytes;
}

bool sameGeometry(const TopLevelAccelerationStructure& structure,
                  std::span<const AccelerationStructureInstance> instances)
{
    if ((int) instances.size() != structure.size())
        return false;

    auto referenced = structure.referencedStructures();

    return std::ranges::all_of(instances,
                               [&](const auto& instance)
                               {
                                   return std::ranges::find(referenced,
                                                            instance.geometry)
                                          != referenced.end();
                               });
}
} // namespace

bool isValidGeometry(std::span<const RayTracingTriangles> geometry)
{
    return !geometry.empty() && std::ranges::all_of(geometry, fitsBuffers);
}

// The native part is given the geometry only where isValidGeometry accepts it:
// a run whose buffers are too short describes nothing that can be built.
BottomLevelAccelerationStructure::BottomLevelAccelerationStructure(
    Device& device,
    std::span<const RayTracingTriangles> geometry,
    AccelerationStructureUsage usage)
    : structureUsage(usage)
    , impl(makeNative(device,
                      isValidGeometry(geometry)
                          ? geometry
                          : std::span<const RayTracingTriangles> {},
                      usage))
{
    for (const auto& run: geometry)
        runs.add(run);

    adoptComputeFallback(device);
}

BottomLevelAccelerationStructure::BottomLevelAccelerationStructure(
    Device& device,
    std::initializer_list<RayTracingTriangles> geometry,
    AccelerationStructureUsage usage)
    : BottomLevelAccelerationStructure(
          device, std::span {geometry.begin(), geometry.size()}, usage)
{
}

BottomLevelAccelerationStructure::~BottomLevelAccelerationStructure() = default;

TopLevelAccelerationStructure::TopLevelAccelerationStructure(
    Device& device, int capacity, AccelerationStructureUsage usage)
    : instanceCapacity(capacity)
    , structureUsage(usage)
    , impl(makeNative(device, capacity, usage))
{
    adoptComputeFallback(device);
}

TopLevelAccelerationStructure::~TopLevelAccelerationStructure() = default;

void recordBuild(void* recording,
                 BottomLevelAccelerationStructure& structure,
                 bool refit)
{
    if (recording == nullptr || !structure.isNativeValid())
        return;

    if (structure.recordNativeBuild(recording, refit))
        structure.markBuilt();
}

void recordBuild(void* recording,
                 TopLevelAccelerationStructure& structure,
                 std::span<const AccelerationStructureInstance> instances,
                 bool refit)
{
    if (recording == nullptr || !structure.isNativeValid())
        return;

    if (structure.recordNativeBuild(recording, instances, refit))
        structure.noteBuild(instances, refit);
}

bool BottomLevelAccelerationStructure::isValid() const
{
    return fallback != nullptr ? fallback->isValid() : isNativeValid();
}

ComputeBottomLevel* BottomLevelAccelerationStructure::computeFallback() const
{
    return fallback.get();
}

void BottomLevelAccelerationStructure::adoptComputeFallback(Device& device)
{
    if (!takesComputeFallback(device))
        return;

    if (isValidGeometry(geometry()) && fitsComputeFallback(geometry()))
        fallback = std::make_unique<ComputeBottomLevel>(device, geometry());
}

bool TopLevelAccelerationStructure::isValid() const
{
    return fallback != nullptr ? fallback->isValid() : isNativeValid();
}

ComputeTopLevel* TopLevelAccelerationStructure::computeFallback() const
{
    return fallback.get();
}

void TopLevelAccelerationStructure::adoptComputeFallback(Device& device)
{
    if (takesComputeFallback(device) && instanceCapacity > 0
        && fitsComputeFallback(instanceCapacity))
        fallback = std::make_unique<ComputeTopLevel>(device, instanceCapacity);
}

std::span<const RayTracingTriangles>
    BottomLevelAccelerationStructure::geometry() const
{
    return {runs.data(), (std::size_t) runs.size()};
}

bool BottomLevelAccelerationStructure::isBuilt() const
{
    return built;
}

AccelerationStructureUsage BottomLevelAccelerationStructure::usage() const
{
    return structureUsage;
}

void BottomLevelAccelerationStructure::markBuilt()
{
    built = true;
}

bool TopLevelAccelerationStructure::isBuilt() const
{
    return built;
}

AccelerationStructureUsage TopLevelAccelerationStructure::usage() const
{
    return structureUsage;
}

int TopLevelAccelerationStructure::capacity() const
{
    return isValid() ? instanceCapacity : 0;
}

int TopLevelAccelerationStructure::size() const
{
    return instanceCount;
}

std::span<const BottomLevelAccelerationStructure* const>
    TopLevelAccelerationStructure::referencedStructures() const
{
    return {referenced.data(), (std::size_t) referenced.size()};
}

void TopLevelAccelerationStructure::noteBuild(
    std::span<const AccelerationStructureInstance> instances, bool refit)
{
    instanceCount = (int) instances.size();
    built = true;

    if (refit)
        return;

    referenced.clear();

    for (const auto& instance: instances)
    {
        if (std::ranges::find(referenced, instance.geometry) == referenced.end())
            referenced.add(instance.geometry);
    }
}

bool canBuild(const BottomLevelAccelerationStructure& structure)
{
    if (!structure.isValid())
    {
        LOG("eacp: build of an invalid bottom-level acceleration structure "
            "ignored");
        return false;
    }

    return true;
}

bool canRefit(const BottomLevelAccelerationStructure& structure)
{
    if (!canBuild(structure))
        return false;

    if (structure.usage() != AccelerationStructureUsage::Refittable
        || !structure.isBuilt())
    {
        LOG("eacp: refit of a bottom-level acceleration structure that is not "
            "Refittable or not yet built ignored; build it instead");
        return false;
    }

    return true;
}

bool canBuild(const TopLevelAccelerationStructure& structure,
              std::span<const AccelerationStructureInstance> instances)
{
    if (!structure.isValid())
    {
        LOG("eacp: build of an invalid top-level acceleration structure "
            "ignored");
        return false;
    }

    if ((int) instances.size() > structure.capacity())
    {
        LOG("eacp: ",
            instances.size(),
            " instances do not fit a top-level acceleration structure of ",
            structure.capacity(),
            "; build ignored");
        return false;
    }

    auto unbuilt = [](const AccelerationStructureInstance& instance)
    {
        return instance.geometry == nullptr || !instance.geometry->isValid()
               || !instance.geometry->isBuilt();
    };

    if (std::ranges::any_of(instances, unbuilt))
    {
        LOG("eacp: a top-level acceleration structure's instance names a "
            "bottom-level structure that is missing, invalid or not built "
            "yet; build ignored");
        return false;
    }

    const auto fallback = structure.computeFallback() != nullptr;
    auto otherPath = [fallback](const AccelerationStructureInstance& instance)
    { return (instance.geometry->computeFallback() != nullptr) != fallback; };

    if (std::ranges::any_of(instances, otherPath))
    {
        LOG("eacp: a top-level acceleration structure and a bottom-level one "
            "it names were made on different ray-query paths (one with the "
            "compute fallback, one without: Device::setRayQueryFallback "
            "changed between them); build ignored");
        return false;
    }

    return true;
}

bool canRefit(const TopLevelAccelerationStructure& structure,
              std::span<const AccelerationStructureInstance> instances)
{
    if (!canBuild(structure, instances))
        return false;

    if (structure.usage() != AccelerationStructureUsage::Refittable
        || !structure.isBuilt() || !sameGeometry(structure, instances))
    {
        LOG("eacp: refit of a top-level acceleration structure that is not "
            "Refittable, not built, or given other instances ignored; build "
            "it instead");
        return false;
    }

    return true;
}
} // namespace eacp::GPU
