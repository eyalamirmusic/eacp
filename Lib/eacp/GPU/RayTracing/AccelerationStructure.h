#pragma once

#include "../Buffer/Buffer.h"

#include <eacp/Core/Maths/Mat4.h>
#include <eacp/Core/Utils/Pimpl.h>

#include <cstdint>
#include <memory>
#include <span>

// Ray tracing's two acceleration structures, which a shader's inline ray
// query (Codegen/RayQuery.h) traces against: the API's own where
// Device::supportsRayQueries() is true, and eacp's compute fallback where
// Device::usesRayQueryFallback() is - WebGPU, every device without
// ray-tracing hardware, and a device the fallback was forced on
// (ComputeAccelerationStructure.h). The two behave the same from here.
//
//     auto mesh = BottomLevelAccelerationStructure {
//         device, {{.vertices = BufferRange::of(positions), .vertexCount = n,
//                   .indices = BufferRange::of(indices), .indexCount = m}}};
//     auto scene = TopLevelAccelerationStructure {device, 16};
//
//     frame.build(mesh);
//     frame.build(scene, {{.transform = placement, .geometry = &mesh, .id = 7}});
//
//     auto pass = frame.beginCompute();
//     shadows.scene = scene;          // a Uniform<AccelerationStructure>
//     pass.dispatch(shadows, width, height);
//
// A build is recorded on a Frame or a CommandBuffer like a copy, with no pass
// open, and a pass begun after it traces the result: eacp allocates the scratch
// memory a build needs and puts the barriers between it and the passes either
// side. See "Ray queries" in Lib/eacp/GPU/README.md.
namespace eacp::GPU
{
class Device;
class ComputeBottomLevel;
class ComputeTopLevel;

// One run of triangles in a bottom-level structure, read from buffers the app
// already has: a position is three floats at the start of each vertex, so a
// vertex buffer whose position comes first is used as it is. Without indices
// every three vertices are a triangle.
//
// The structure keeps these ranges and reads the buffers at every build and
// refit, so the buffers must outlive the structure; their contents may change
// between builds.
struct RayTracingTriangles
{
    BufferRange vertices;
    int vertexCount = 0;
    std::int64_t vertexStride = 3 * sizeof(float);

    BufferRange indices;
    int indexCount = 0;
    IndexFormat indexFormat = IndexFormat::UInt32;

    // An opaque triangle is committed the moment a ray meets it. A ray query's
    // candidate loop sees the others and decides, which is the alpha test.
    bool opaque = true;
};

// Whether a structure will be refitted - its vertices or instances moved, the
// same triangles or instances kept - rather than built again. A refit is far
// cheaper than a build and traces somewhat slower after large movement; a
// Static structure traces fastest and can only be rebuilt.
enum class AccelerationStructureUsage
{
    Static,
    Refittable
};

// Triangle geometry in its own object space: a mesh's bounding volume
// hierarchy, placed in a scene by a TopLevelAccelerationStructure's instances.
class BottomLevelAccelerationStructure
{
public:
    // Invalid where geometry is empty, or where a run's buffers are invalid or
    // too short for its counts - and, for the compute fallback, where a run's
    // vertex offset or stride is not a multiple of four bytes, its index
    // offset not one of its index size, or it holds more than
    // ComputeBottomLevel::maxTriangles. Nothing is built until a Frame or
    // CommandBuffer records it.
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

    // What it is built from: the runs it was made with, in order. A hit's
    // geometry index is a place in this list.
    std::span<const RayTracingTriangles> geometry() const;

    // Internal, for the backends: the native structure - on Metal the
    // id<MTLAccelerationStructure>, bridged; on D3D12 the ID3D12Resource
    // holding it; on Vulkan a VulkanAccelerationStructureData*, the handle
    // with its buffer and address; null where invalid and on the web - its
    // GPU address where the API has one (zero on Metal and the web), and the
    // hook the build recorder calls.
    void* nativeStructure() const;
    std::uint64_t gpuAddress() const;
    void markBuilt();

    // Internal: the compute fallback's structure (ComputeAccelerationStructure.h)
    // where it was made on a device that takes the fallback
    // (Device::usesRayQueryFallback), null otherwise.
    ComputeBottomLevel* computeFallback() const;

private:
    bool isNativeValid() const;
    void adoptComputeFallback(Device& device);

    Vector<RayTracingTriangles> runs;
    AccelerationStructureUsage structureUsage;
    bool built = false;

    struct Native;
    Pimpl<Native> impl;
    std::unique_ptr<ComputeBottomLevel> fallback;
};

// A placed bottom-level structure. transform is object to world (only its top
// three rows are used); id is what a ray query reports as the hit's instance
// id, 24 bits; a ray sees the instance only when its mask shares a bit with
// the ray's, 8 bits.
struct AccelerationStructureInstance
{
    Maths::Mat4 transform;
    const BottomLevelAccelerationStructure* geometry = nullptr;
    std::uint32_t id = 0;
    std::uint32_t mask = 0xffu;
};

// The scene a ray query traces: up to capacity instances of bottom-level
// structures. Each one referenced must outlive every pass that traces this
// structure.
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

    // How many instances the last build or refit placed.
    int size() const;

    // The bottom-level structures the last build or refit referenced, each
    // once: what a Metal pass marks resident beside this one.
    std::span<const BottomLevelAccelerationStructure* const>
        referencedStructures() const;

    // Internal, for the backends: as for the bottom level, and the hook the
    // build recorder calls with the instances it recorded. A refit keeps the
    // referenced list, and its order, from the build before it.
    void* nativeStructure() const;
    std::uint64_t gpuAddress() const;
    void noteBuild(std::span<const AccelerationStructureInstance> instances,
                   bool refit);

    // Internal: as for the bottom level. A pass binds a fallback structure's
    // records as a storage buffer at the scene's slot.
    ComputeTopLevel* computeFallback() const;

private:
    bool isNativeValid() const;
    void adoptComputeFallback(Device& device);

    int instanceCapacity = 0;
    AccelerationStructureUsage structureUsage;
    Vector<const BottomLevelAccelerationStructure*> referenced;
    int instanceCount = 0;
    bool built = false;

    struct Native;
    Pimpl<Native> impl;
    std::unique_ptr<ComputeTopLevel> fallback;
};

// Whether runs are something a bottom-level structure can be made of: at least
// one, each with valid buffers long enough for its counts and whole triangles.
// The backends' constructors ask it.
bool isValidGeometry(std::span<const RayTracingTriangles> geometry);

// The checks a build and a refit make before anything is recorded, shared by
// Frame and CommandBuffer. A refused one is traced and records nothing.
bool canBuild(const BottomLevelAccelerationStructure& structure);
bool canRefit(const BottomLevelAccelerationStructure& structure);
bool canBuild(const TopLevelAccelerationStructure& structure,
              std::span<const AccelerationStructureInstance> instances);
bool canRefit(const TopLevelAccelerationStructure& structure,
              std::span<const AccelerationStructureInstance> instances);
} // namespace eacp::GPU
