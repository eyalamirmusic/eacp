#include "AccelerationStructureRecorder.h"
#include "ComputeAccelerationStructure.h"

// WebGPU has no ray tracing: every structure is the compute fallback's
// (ComputeAccelerationStructure.h), and nothing native ever records.

namespace eacp::GPU
{
struct BottomLevelAccelerationStructure::Native
{
};

struct TopLevelAccelerationStructure::Native
{
};

BottomLevelAccelerationStructure::BottomLevelAccelerationStructure(
    Device& device,
    std::span<const RayTracingTriangles> geometry,
    AccelerationStructureUsage usage)
    : structureUsage(usage)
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

bool BottomLevelAccelerationStructure::isNativeValid() const
{
    return false;
}

void* BottomLevelAccelerationStructure::nativeStructure() const
{
    return nullptr;
}

std::uint64_t BottomLevelAccelerationStructure::gpuAddress() const
{
    return 0;
}

TopLevelAccelerationStructure::TopLevelAccelerationStructure(
    Device& device, int capacity, AccelerationStructureUsage usage)
    : instanceCapacity(capacity)
    , structureUsage(usage)
{
    adoptComputeFallback(device);
}

TopLevelAccelerationStructure::~TopLevelAccelerationStructure() = default;

bool TopLevelAccelerationStructure::isNativeValid() const
{
    return false;
}

void* TopLevelAccelerationStructure::nativeStructure() const
{
    return nullptr;
}

std::uint64_t TopLevelAccelerationStructure::gpuAddress() const
{
    return 0;
}

void recordBuild(void*, BottomLevelAccelerationStructure&, bool) {}

void recordBuild(void*,
                 TopLevelAccelerationStructure&,
                 std::span<const AccelerationStructureInstance>,
                 bool)
{
}
} // namespace eacp::GPU
