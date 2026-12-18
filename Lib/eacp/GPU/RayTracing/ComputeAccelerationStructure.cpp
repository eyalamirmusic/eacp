#include "ComputeAccelerationStructure.h"

#include "ComputeBvhKernels.h"

#include "../Codegen/RayQueryFallbackLayout.h"
#include "../CommandBuffer/CommandBuffer.h"
#include "../Device/Device.h"
#include "../Frame/Frame.h"

#include <eacp/Core/Utils/Logging.h>

#include <algorithm>
#include <bit>
#include <cstring>

namespace eacp::GPU
{
namespace
{
using namespace RayQueryFallback;

constexpr std::int64_t recordBytes = recordWords * 4;
constexpr std::int64_t wordBytes = 4;

// Room for one record at least: a zero-length buffer is no buffer on WebGPU.
Buffer makeStorage(Device& device, std::int64_t bytes)
{
    return Buffer {device,
                   nullptr,
                   std::max<std::int64_t>(bytes, recordBytes),
                   BufferUsage::Storage};
}

constexpr int sortedLength(int leafCount)
{
    return (int) std::bit_ceil((unsigned) std::max(leafCount, 1));
}

constexpr std::int64_t largestDispatchOver(int leafCount)
{
    return std::max<std::int64_t>(nodeCountFor(leafCount) + 1,
                                  sortedLength(leafCount));
}

static_assert(largestDispatchOver(maxComputeLeaves) <= 65535 * 64);

int triangleCountOf(const RayTracingTriangles& run)
{
    return (run.indices.isValid() ? run.indexCount : run.vertexCount) / 3;
}

std::int64_t indexBytesOf(const RayTracingTriangles& run)
{
    return run.indexFormat == IndexFormat::UInt16 ? 2 : 4;
}

ComputeBvh::Kernels* kernelsFor(Device& device)
{
    auto& kernels = device.perDevice<ComputeBvh::Kernels>();
    kernels.prepareOnce(device);

    if (!kernels.isValid())
    {
        LOG("eacp: the ray-query fallback's build kernels did not compile on "
            "this device; the acceleration structure was not built");
        return nullptr;
    }

    return &kernels;
}

// The tree over `leafCount` leaves whose boxes are in scratch.boxes, written
// as nodes into `records` from `firstRecord`. A refit keeps the order and the
// hierarchy of the build before it.
void recordLinearBvh(ComputePass& pass,
                     ComputeBvh::Kernels& kernels,
                     ComputeBvhScratch& scratch,
                     int leafCount,
                     const Buffer& records,
                     int firstRecord,
                     bool refit)
{
    const auto nodes = nodeCountFor(leafCount);
    const auto leaves = (std::uint32_t) leafCount;

    kernels.resetBounds.bounds = scratch.bounds;
    pass.dispatch(kernels.resetBounds, nodes + 1);

    if (!refit)
    {
        auto& centres = kernels.centreBounds;
        centres.boxes = scratch.boxes;
        centres.bounds = scratch.bounds;
        centres.sceneEntry = (std::uint32_t) nodes;
        pass.dispatch(centres, leafCount);

        const auto length = sortedLength(leafCount);

        auto& morton = kernels.mortonCodes;
        morton.boxes = scratch.boxes;
        morton.bounds = scratch.bounds;
        morton.keys = scratch.keys;
        morton.leaves = scratch.leaves;
        morton.leafCount = leaves;
        morton.sceneEntry = (std::uint32_t) nodes;
        pass.dispatch(morton, length);

        auto& sort = kernels.bitonicStep;
        sort.keys = scratch.keys;
        sort.leaves = scratch.leaves;

        for (auto span = 2; span <= length; span *= 2)
        {
            for (auto distance = span / 2; distance > 0; distance /= 2)
            {
                sort.span = (std::uint32_t) span;
                sort.distance = (std::uint32_t) distance;
                pass.dispatch(sort, length / 2);
            }
        }

        auto& hierarchy = kernels.hierarchy;
        hierarchy.keys = scratch.keys;
        hierarchy.children = scratch.children;
        hierarchy.parents = scratch.parents;
        hierarchy.leafCount = leaves;
        pass.dispatch(hierarchy, std::max(leafCount - 1, 1));
    }

    auto& climb = kernels.climb;
    climb.boxes = scratch.boxes;
    climb.leaves = scratch.leaves;
    climb.parents = scratch.parents;
    climb.bounds = scratch.bounds;
    climb.leafCount = leaves;
    pass.dispatch(climb, leafCount);

    auto& write = kernels.writeNodes;
    write.bounds = scratch.bounds;
    write.leaves = scratch.leaves;
    write.children = scratch.children;
    write.parents = scratch.parents;
    write.records = records;
    write.leafCount = leaves;
    write.firstRecord = (std::uint32_t) firstRecord;
    pass.dispatch(write, nodes);
}

struct InstanceInput
{
    std::uint32_t worldToObject[12];
    std::uint32_t objectToWorld[12];
    std::uint32_t meta[4];
    std::uint32_t unused[4];
};

static_assert(sizeof(InstanceInput) == 8 * recordBytes);

void writeRows(std::uint32_t* rows, const Maths::Mat4& matrix)
{
    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 4; ++column)
            rows[row * 4 + column] =
                std::bit_cast<std::uint32_t>(matrix.at(column, row));
}
} // namespace

bool takesComputeFallback(const Device& device)
{
    return device.usesRayQueryFallback();
}

bool tracesOnSamePath(const TopLevelAccelerationStructure& structure,
                      bool programUsesFallback)
{
    if ((structure.computeFallback() != nullptr) == programUsesFallback)
        return true;

    LOG("eacp: a program prepared ",
        programUsesFallback ? "with" : "without",
        " the ray-query compute fallback was handed an acceleration structure "
        "made ",
        programUsesFallback ? "without" : "with",
        " it (Device::setRayQueryFallback changed between them); an empty "
        "scene was bound instead");
    return false;
}

namespace
{
// One per Device and path (Device::perDevice), the path being the type.
template <bool onFallback>
struct EmptyScene
{
    const TopLevelAccelerationStructure* get(Device& device)
    {
        if (!attempted)
        {
            attempted = true;
            build(device);
        }

        return structure && structure->isBuilt() ? &*structure : nullptr;
    }

    void build(Device& device)
    {
        structure.emplace(device, 1);

        if (!structure->isValid())
            return;

        auto commands = device.makeCommandBuffer();
        commands.build(*structure, {});
        commands.commit();
    }

    bool attempted = false;
    std::optional<TopLevelAccelerationStructure> structure;
};
} // namespace

const TopLevelAccelerationStructure* emptySceneFor(Device& device)
{
    if (device.usesRayQueryFallback())
        return device.perDevice<EmptyScene<true>>().get(device);

    return device.perDevice<EmptyScene<false>>().get(device);
}

const TopLevelAccelerationStructure*
    sceneToBind(const TopLevelAccelerationStructure* assigned,
                const TopLevelAccelerationStructure* emptyScene,
                bool programUsesFallback)
{
    if (assigned != nullptr && tracesOnSamePath(*assigned, programUsesFallback)
        && assigned->isBuilt())
        return assigned;

    return emptyScene;
}

bool fitsComputeFallback(std::span<const RayTracingTriangles> runs)
{
    auto total = std::int64_t {0};

    for (const auto& run: runs)
    {
        const auto aligned = run.vertices.offset % wordBytes == 0
                             && run.vertexStride % wordBytes == 0
                             && (!run.indices.isValid()
                                 || run.indices.offset % indexBytesOf(run) == 0);

        if (!aligned)
        {
            LOG("eacp: the ray-query fallback reads vertices whose offset and "
                "stride are multiples of four bytes, and indices at an offset "
                "that is a multiple of their size; this bottom-level "
                "acceleration structure is invalid");
            return false;
        }

        total += triangleCountOf(run);
    }

    if (total > ComputeBottomLevel::maxTriangles)
    {
        LOG("eacp: ",
            total,
            " triangles are more than one bottom-level acceleration structure "
            "of the ray-query fallback holds (",
            ComputeBottomLevel::maxTriangles,
            "); split the mesh");
        return false;
    }

    return true;
}

bool fitsComputeFallback(int instanceCapacity)
{
    if (instanceCapacity <= ComputeTopLevel::maxInstances)
        return true;

    LOG("eacp: a top-level acceleration structure of the ray-query fallback "
        "holds at most ",
        ComputeTopLevel::maxInstances,
        " instances, not ",
        instanceCapacity,
        "; this top-level acceleration structure is invalid");
    return false;
}

ComputeBvhScratch::ComputeBvhScratch(Device& device, int leafCapacity)
    : boxes(makeStorage(device, (std::int64_t) leafCapacity * 2 * recordBytes))
    , keys(
          makeStorage(device, (std::int64_t) sortedLength(leafCapacity) * wordBytes))
    , leaves(
          makeStorage(device, (std::int64_t) sortedLength(leafCapacity) * wordBytes))
    , children(makeStorage(
          device, (std::int64_t) std::max(leafCapacity - 1, 1) * 2 * wordBytes))
    , parents(
          makeStorage(device, (std::int64_t) nodeCountFor(leafCapacity) * wordBytes))
    , bounds(makeStorage(
          device, (std::int64_t) (nodeCountFor(leafCapacity) + 1) * 6 * wordBytes))
{
}

bool ComputeBvhScratch::isValid() const
{
    return boxes.isValid() && keys.isValid() && leaves.isValid()
           && children.isValid() && parents.isValid() && bounds.isValid();
}

ComputeBottomLevel::ComputeBottomLevel(Device& deviceToUse,
                                       std::span<const RayTracingTriangles> runs)
    : device(deviceToUse)
{
    for (const auto& run: runs)
        triangles += triangleCountOf(run);

    data.emplace(makeStorage(device, (std::int64_t) recordCount() * recordBytes));
    scratch.emplace(device, triangles);
}

bool ComputeBottomLevel::isValid() const
{
    return triangles > 0 && data->isValid() && scratch->isValid();
}

int ComputeBottomLevel::triangleCount() const
{
    return triangles;
}

int ComputeBottomLevel::recordCount() const
{
    return nodeCountFor(triangles) * nodeRecords + triangles * triangleRecords;
}

const Buffer& ComputeBottomLevel::records() const
{
    return *data;
}

template <typename Recorder>
void ComputeBottomLevel::record(Recorder& recorder,
                                std::span<const RayTracingTriangles> runs,
                                bool refit)
{
    auto* kernels = kernelsFor(device);

    if (kernels == nullptr || !isValid())
        return;

    auto pass = recorder.beginCompute();
    auto& gather = kernels->gatherTriangles;
    auto first = 0;
    auto geometry = 0u;

    for (const auto& run: runs)
    {
        const auto indexed = run.indices.isValid();
        const auto& indices = indexed ? *run.indices.buffer : *run.vertices.buffer;

        gather.vertices = *run.vertices.buffer;
        gather.indices = indices;
        gather.records = *data;
        gather.boxes = scratch->boxes;
        gather.vertexWord = (std::uint32_t) (run.vertices.offset / wordBytes);
        gather.strideWords = (std::uint32_t) (run.vertexStride / wordBytes);
        gather.indexMode =
            indexed ? (run.indexFormat == IndexFormat::UInt16 ? 1u : 2u) : 0u;
        gather.firstIndex =
            indexed ? (std::uint32_t) (run.indices.offset / indexBytesOf(run)) : 0u;
        gather.firstTriangle = (std::uint32_t) first;
        gather.geometry = geometry++;
        gather.flags = run.opaque ? opaqueFlag : 0u;
        gather.triangleRecord =
            (std::uint32_t) (nodeCountFor(triangles) * nodeRecords);

        const auto count = triangleCountOf(run);
        pass.dispatch(gather, count);
        first += count;
    }

    recordLinearBvh(pass, *kernels, *scratch, triangles, *data, 0, refit);
}

ComputeTopLevel::ComputeTopLevel(Device& deviceToUse, int capacity)
    : device(deviceToUse)
    , instanceCapacity(capacity)
    , instanceInputs(makeStorage(device, (std::int64_t) sizeof(InstanceInput)))
{
    scratch.emplace(device, capacity);
}

bool ComputeTopLevel::isValid() const
{
    return instanceCapacity > 0 && scratch->isValid();
}

const Buffer* ComputeTopLevel::records() const
{
    return data && data->isValid() ? &*data : nullptr;
}

int ComputeTopLevel::firstInstanceRecord() const
{
    return headerRecords + nodeCountFor(instanceCapacity) * nodeRecords;
}

// Where each bottom level referenced is copied: after the instances, each
// once, in the order the instances first name them.
void ComputeTopLevel::place(std::span<const AccelerationStructureInstance> instances)
{
    placements.clear();
    auto next = firstInstanceRecord() + instanceCapacity * instanceRecords;

    for (const auto& instance: instances)
    {
        auto same = [&](const Placement& placement)
        { return placement.structure == instance.geometry; };

        if (std::ranges::any_of(placements, same))
            continue;

        placements.add({instance.geometry, next});
        next += instance.geometry->computeFallback()->recordCount();
    }

    usedRecords = next;
    const auto bytes = (std::int64_t) next * recordBytes;

    if (!data || !data->isValid() || data->size() < bytes)
    {
        data.reset();
        data.emplace(makeStorage(device, bytes));
    }
}

template <typename Recorder>
void ComputeTopLevel::record(
    Recorder& recorder,
    std::span<const AccelerationStructureInstance> instances,
    bool refit)
{
    auto* kernels = kernelsFor(device);

    if (kernels == nullptr || !isValid())
        return;

    if (!refit || records() == nullptr)
        place(instances);

    if (records() == nullptr)
        return;

    const auto count = (int) instances.size();
    auto inputs = Vector<InstanceInput> {};
    inputs.resize(std::max(count, 1));

    for (auto index = 0; index < count; ++index)
    {
        const auto& instance = instances[(std::size_t) index];
        auto& input = inputs[index];
        auto placed = std::ranges::find_if(
            placements,
            [&](const Placement& placement)
            { return placement.structure == instance.geometry; });
        const auto* bottom = instance.geometry->computeFallback();

        input = {};
        writeRows(input.worldToObject, instance.transform.inverted());
        writeRows(input.objectToWorld, instance.transform);
        input.meta[0] = (std::uint32_t) placed->firstRecord;
        input.meta[1] =
            (std::uint32_t) (placed->firstRecord
                             + nodeCountFor(bottom->triangleCount()) * nodeRecords);
        input.meta[2] = instance.id & 0xffffffu;
        input.meta[3] = instance.mask & 0xffu;
    }

    instanceInputs =
        Buffer {device,
                inputs.data(),
                (std::int64_t) inputs.size() * (std::int64_t) sizeof(InstanceInput),
                BufferUsage::Storage};

    for (const auto& placement: placements)
    {
        const auto* bottom = placement.structure->computeFallback();
        recorder.copy(bottom->records(),
                      *data,
                      0,
                      (std::int64_t) placement.firstRecord * recordBytes,
                      (std::int64_t) bottom->recordCount() * recordBytes);
    }

    auto pass = recorder.beginCompute();

    auto& placeKernel = kernels->placeInstances;
    placeKernel.inputs = instanceInputs;
    placeKernel.scene = *data;
    placeKernel.boxes = scratch->boxes;
    placeKernel.count = (std::uint32_t) count;
    placeKernel.nodeRecord = (std::uint32_t) headerRecords;
    placeKernel.instanceRecord = (std::uint32_t) firstInstanceRecord();
    placeKernel.lastRecord = (std::uint32_t) (usedRecords - 1);
    pass.dispatch(placeKernel, std::max(count, 1));

    if (count > 0)
        recordLinearBvh(
            pass, *kernels, *scratch, count, *data, headerRecords, refit);
}

template <typename Recorder>
void recordComputeBuild(Recorder& recorder,
                        BottomLevelAccelerationStructure& structure,
                        bool refit)
{
    structure.computeFallback()->record(recorder, structure.geometry(), refit);
    structure.markBuilt();
}

template <typename Recorder>
void recordComputeBuild(Recorder& recorder,
                        TopLevelAccelerationStructure& structure,
                        std::span<const AccelerationStructureInstance> instances,
                        bool refit)
{
    structure.computeFallback()->record(recorder, instances, refit);
    structure.noteBuild(instances, refit);
}

template void recordComputeBuild(Frame&, BottomLevelAccelerationStructure&, bool);
template void
    recordComputeBuild(CommandBuffer&, BottomLevelAccelerationStructure&, bool);
template void recordComputeBuild(Frame&,
                                 TopLevelAccelerationStructure&,
                                 std::span<const AccelerationStructureInstance>,
                                 bool);
template void recordComputeBuild(CommandBuffer&,
                                 TopLevelAccelerationStructure&,
                                 std::span<const AccelerationStructureInstance>,
                                 bool);
} // namespace eacp::GPU
