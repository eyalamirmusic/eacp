#pragma once

#include "AccelerationStructure.h"

#include <optional>

// Layout: "The compute fallback" in Lib/eacp/GPU/README.md.
namespace eacp::GPU
{
// Triangles in a bottom level, instances in a top level.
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

// fitsComputeFallback logs the reason where it returns false.
bool takesComputeFallback(const Device& device);
bool fitsComputeFallback(std::span<const RayTracingTriangles> runs);
bool fitsComputeFallback(int instanceCapacity);

// Logs where it returns false.
bool tracesOnSamePath(const TopLevelAccelerationStructure& structure,
                      bool programUsesFallback);

// A built top level with no instances, once per Device and path; null where it
// could not be made.
const TopLevelAccelerationStructure* emptySceneFor(Device& device);

// `assigned` where it is built on the program's path, else `emptyScene`.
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
