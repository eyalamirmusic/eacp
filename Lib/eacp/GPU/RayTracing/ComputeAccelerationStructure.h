#pragma once

#include "AccelerationStructure.h"

#include <optional>

// The compute fallback of the two acceleration structures: what a
// BottomLevelAccelerationStructure and a TopLevelAccelerationStructure hold
// where Device::usesRayQueryFallback() is true, built by compute kernels
// (ComputeBvhKernels.h) recorded on the same Frame or CommandBuffer a hardware
// build would be, into the records Codegen/RayQueryFallbackLayout.h describes.
//
// A bottom level is one storage buffer: its nodes, then its triangles. A top
// level is one storage buffer too, the one a pass binds at the scene's slot:
// a header, its own nodes and instances, and a copy of every bottom level its
// instances reference, made as it is built or refitted - which is why a top
// level built over a refitted bottom level is rebuilt or refitted after it,
// as with hardware. Each keeps the scratch a linear BVH build needs, so a
// refit allocates nothing.
namespace eacp::GPU
{
// The most leaves one level of the fallback holds: triangles in a bottom
// level, instances in a top level. The kernels that build or refit a level
// are dispatched over at most twice as many threads, in groups of 64, and
// D3D12 and Vulkan take a 1D dispatch as one row of at most 65535 groups.
inline constexpr int maxComputeLeaves = 65535 * 32;

// A linear BVH's working buffers, for up to `leafCapacity` leaves.
struct ComputeBvhScratch
{
    ComputeBvhScratch(Device& device, int leafCapacity);

    bool isValid() const;

    Buffer boxes;
    Buffer keys;
    Buffer leaves;
    Buffer children;
    Buffer parents;
    Buffer bounds;
};

class ComputeBottomLevel
{
public:
    static constexpr int maxTriangles = maxComputeLeaves;

    ComputeBottomLevel(Device& device, std::span<const RayTracingTriangles> runs);

    bool isValid() const;
    int triangleCount() const;

    // Records in the structure: its nodes, then its triangles.
    int recordCount() const;
    const Buffer& records() const;

    template <typename Recorder>
    void record(Recorder& recorder,
                std::span<const RayTracingTriangles> runs,
                bool refit);

private:
    Device& device;
    int triangles = 0;
    std::optional<Buffer> data;
    std::optional<ComputeBvhScratch> scratch;
};

class ComputeTopLevel
{
public:
    static constexpr int maxInstances = maxComputeLeaves;

    ComputeTopLevel(Device& device, int capacity);

    bool isValid() const;

    // What a pass binds at the scene's slot; null until the first build.
    const Buffer* records() const;

    template <typename Recorder>
    void record(Recorder& recorder,
                std::span<const AccelerationStructureInstance> instances,
                bool refit);

private:
    struct Placement
    {
        const BottomLevelAccelerationStructure* structure = nullptr;
        int firstRecord = 0;
    };

    int firstInstanceRecord() const;
    void place(std::span<const AccelerationStructureInstance> instances);

    Device& device;
    int instanceCapacity = 0;
    int usedRecords = 0;
    std::optional<Buffer> data;
    Buffer instanceInputs;
    Vector<Placement> placements;
    std::optional<ComputeBvhScratch> scratch;
};

// Whether a structure made on `device` takes the compute fallback, and the
// reason a run of geometry or a top level's capacity cannot, logged, where it
// cannot.
bool takesComputeFallback(const Device& device);
bool fitsComputeFallback(std::span<const RayTracingTriangles> runs);
bool fitsComputeFallback(int instanceCapacity);

// Whether a program prepared with (or without) the fallback traces this
// structure: both made on the same path. Logs, once per program bind, where
// not, as the backend would otherwise read one as the other.
bool tracesOnSamePath(const TopLevelAccelerationStructure& structure,
                      bool programUsesFallback);

// A top level built over no instances, on the path `device` traces on now,
// made and built once per Device and path; null where it could not be. A
// ray-query program prepared on that path binds it at a scene slot its own
// structure cannot take, so every ray misses there, rather than the backend
// tracing whatever the slot held: on D3D12 a plain buffer, read as a
// structure, and on Metal nothing at all.
const TopLevelAccelerationStructure* emptySceneFor(Device& device);

// What a program prepared with (or without) the fallback binds at a scene
// slot: the structure assigned, where it is built on the program's path, and
// the program's empty scene otherwise - unassigned, invalid, not yet built,
// or made on the other path.
const TopLevelAccelerationStructure*
    sceneToBind(const TopLevelAccelerationStructure* assigned,
                const TopLevelAccelerationStructure* emptyScene,
                bool programUsesFallback);

// A build or a refit of either level's fallback, recorded on a Frame or a
// CommandBuffer with no pass open. canBuild or canRefit has already passed.
template <typename Recorder>
void recordComputeBuild(Recorder& recorder,
                        BottomLevelAccelerationStructure& structure,
                        bool refit);

template <typename Recorder>
void recordComputeBuild(Recorder& recorder,
                        TopLevelAccelerationStructure& structure,
                        std::span<const AccelerationStructureInstance> instances,
                        bool refit);
} // namespace eacp::GPU
