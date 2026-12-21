#include "AccelerationStructure.h"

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

Pimpl<BottomLevelAccelerationStructure::Native>
    BottomLevelAccelerationStructure::makeNative(
        Device&, std::span<const RayTracingTriangles>, AccelerationStructureUsage)
{
    return {};
}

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

bool BottomLevelAccelerationStructure::recordNativeBuild(void*, bool)
{
    return false;
}

Pimpl<TopLevelAccelerationStructure::Native>
    TopLevelAccelerationStructure::makeNative(Device&,
                                              int,
                                              AccelerationStructureUsage)
{
    return {};
}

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

bool TopLevelAccelerationStructure::recordNativeBuild(
    void*, std::span<const AccelerationStructureInstance>, bool)
{
    return false;
}
} // namespace eacp::GPU
