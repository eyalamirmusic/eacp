#pragma once

#include "../Buffer/Buffer.h"

#include <eacp/Core/Maths/Mat4.h>
#include <eacp/Core/Utils/Pimpl.h>

#include <cstdint>
#include <memory>
#include <span>

// Usage: "Ray queries" in Lib/eacp/GPU/README.md.
namespace eacp::GPU
{
class Device;
class ComputeBottomLevel;
class ComputeTopLevel;

// A position is three floats at the start of each vertex. The buffers must
// outlive the structure; their contents may change between builds.
struct RayTracingTriangles
{
    BufferRange vertices;
    int vertexCount = 0;
    std::int64_t vertexStride = 3 * sizeof(float);

    BufferRange indices;
    int indexCount = 0;
    IndexFormat indexFormat = IndexFormat::UInt32;

    // A non-opaque triangle goes to the ray query's candidate loop.
    bool opaque = true;
};

enum class AccelerationStructureUsage
{
    Static,
    Refittable
};

class BottomLevelAccelerationStructure
{
public:
    // Nothing is built until a Frame or CommandBuffer records it.
    BottomLevelAccelerationStructure(
        Device& device,
        std::span<const RayTracingTriangles> geometry,
        AccelerationStructureUsage usage = AccelerationStructureUsage::Static);

    BottomLevelAccelerationStructure(
        Device& device,
        std::initializer_list<RayTracingTriangles> geometry,
        AccelerationStructureUsage usage = AccelerationStructureUsage::Static);

    ~BottomLevelAccelerationStructure();

    BottomLevelAccelerationStructure(const BottomLevelAccelerationStructure&) =
        delete;
    BottomLevelAccelerationStructure&
        operator=(const BottomLevelAccelerationStructure&) = delete;

    bool isValid() const;
    bool isBuilt() const;
    AccelerationStructureUsage usage() const;

    // A hit's geometry index is a place in this list.
    std::span<const RayTracingTriangles> geometry() const;

    // Internal, for the backends. Null where invalid and on the web.
    void* nativeStructure() const;
    std::uint64_t gpuAddress() const;
    void markBuilt();

    // Internal. Null unless the device takes the ray-query fallback.
    ComputeBottomLevel* computeFallback() const;

private:
    struct Native;

    friend void recordBuild(void* recording,
                            BottomLevelAccelerationStructure& structure,
                            bool refit);

    static Pimpl<Native> makeNative(Device& device,
                                    std::span<const RayTracingTriangles> geometry,
                                    AccelerationStructureUsage usage);
    bool isNativeValid() const;
    bool recordNativeBuild(void* recording, bool refit);
    void adoptComputeFallback(Device& device);

    Vector<RayTracingTriangles> runs;
    AccelerationStructureUsage structureUsage;
    bool built = false;

    Pimpl<Native> impl;
    std::unique_ptr<ComputeBottomLevel> fallback;
};

// transform is object to world (top three rows used); id is 24 bits, mask 8.
struct AccelerationStructureInstance
{
    Maths::Mat4 transform;
    const BottomLevelAccelerationStructure* geometry = nullptr;
    std::uint32_t id = 0;
    std::uint32_t mask = 0xffu;
};

// Each bottom level referenced must outlive every pass that traces this one.
class TopLevelAccelerationStructure
{
public:
    TopLevelAccelerationStructure(
        Device& device,
        int capacity,
        AccelerationStructureUsage usage = AccelerationStructureUsage::Static);

    ~TopLevelAccelerationStructure();

    TopLevelAccelerationStructure(const TopLevelAccelerationStructure&) = delete;
    TopLevelAccelerationStructure&
        operator=(const TopLevelAccelerationStructure&) = delete;

    bool isValid() const;
    bool isBuilt() const;
    AccelerationStructureUsage usage() const;
    int capacity() const;

    // Instances placed by the last build or refit.
    int size() const;

    // Each bottom level the last build or refit referenced, once.
    std::span<const BottomLevelAccelerationStructure* const>
        referencedStructures() const;

    // Internal, for the backends.
    void* nativeStructure() const;
    std::uint64_t gpuAddress() const;
    void noteBuild(std::span<const AccelerationStructureInstance> instances,
                   bool refit);

    // Internal. Null unless the device takes the ray-query fallback.
    ComputeTopLevel* computeFallback() const;

private:
    struct Native;

    friend void recordBuild(void* recording,
                            TopLevelAccelerationStructure& structure,
                            std::span<const AccelerationStructureInstance> instances,
                            bool refit);

    static Pimpl<Native>
        makeNative(Device& device, int capacity, AccelerationStructureUsage usage);
    bool isNativeValid() const;
    bool recordNativeBuild(void* recording,
                           std::span<const AccelerationStructureInstance> instances,
                           bool refit);
    void adoptComputeFallback(Device& device);

    int instanceCapacity = 0;
    AccelerationStructureUsage structureUsage;
    Vector<const BottomLevelAccelerationStructure*> referenced;
    int instanceCount = 0;
    bool built = false;

    Pimpl<Native> impl;
    std::unique_ptr<ComputeTopLevel> fallback;
};

bool isValidGeometry(std::span<const RayTracingTriangles> geometry);

// A refused build or refit is logged and records nothing.
bool canBuild(const BottomLevelAccelerationStructure& structure);
bool canRefit(const BottomLevelAccelerationStructure& structure);
bool canBuild(const TopLevelAccelerationStructure& structure,
              std::span<const AccelerationStructureInstance> instances);
bool canRefit(const TopLevelAccelerationStructure& structure,
              std::span<const AccelerationStructureInstance> instances);
} // namespace eacp::GPU
