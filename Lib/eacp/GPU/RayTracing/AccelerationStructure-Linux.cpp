#include "AccelerationStructureRecorder.h"
#include "ComputeAccelerationStructure.h"

#include "../Device/Device.h"
#include "../Vulkan/VulkanAccelerationStructures.h"
#include "../Vulkan/VulkanTypes.h"

#include <eacp/Core/Utils/Logging.h>

#include <algorithm>
#include <cstring>

// VK_KHR_acceleration_structure, built on the device (never on the host). Each
// structure owns its scratch, sized for the larger of a build and a refit.
// A top-level build reads its instances from the recording's upload arena, by
// address: the bytes are written as the build is recorded and live until that
// recording completes, so a frame still in flight never sees them change and no
// ring of instance buffers is needed.

namespace eacp::GPU
{
namespace
{
bool hasRayQueries(Device& device)
{
    return device.isValid() && getVulkanShared().supportsRayQueries()
           && !device.usesRayQueryFallback();
}

VkBuildAccelerationStructureFlagsKHR buildFlagsFor(AccelerationStructureUsage usage)
{
    if (usage == AccelerationStructureUsage::Refittable)
        return VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;

    return VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
}

VkAccelerationStructureBuildGeometryInfoKHR
    describeBuild(VkAccelerationStructureTypeKHR type,
                  VkBuildAccelerationStructureFlagsKHR flags,
                  const Vector<VkAccelerationStructureGeometryKHR>& geometries)
{
    VkAccelerationStructureBuildGeometryInfoKHR build = {};
    build.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    build.type = type;
    build.flags = flags;
    build.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    build.geometryCount = static_cast<std::uint32_t>(geometries.size());
    build.pGeometries = geometries.data();
    return build;
}

VkAccelerationStructureBuildSizesInfoKHR
    querySizes(const VkAccelerationStructureBuildGeometryInfoKHR& build,
               const Vector<std::uint32_t>& maxPrimitiveCounts)
{
    VkAccelerationStructureBuildSizesInfoKHR sizes = {};
    sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;

    vkGetAccelerationStructureBuildSizesKHR(
        getVulkanShared().getDevice(),
        VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
        &build,
        maxPrimitiveCounts.data(),
        &sizes);

    return sizes;
}

VulkanAccelerationStructureData
    makeStructure(VkAccelerationStructureTypeKHR type,
                  VkBuildAccelerationStructureFlagsKHR flags,
                  const Vector<VkAccelerationStructureGeometryKHR>& geometries,
                  const Vector<std::uint32_t>& maxPrimitiveCounts)
{
    const auto& shared = getVulkanShared();
    const auto sizes =
        querySizes(describeBuild(type, flags, geometries), maxPrimitiveCounts);

    return makeVulkanAccelerationStructure(shared.getDevice(),
                                           shared.getAllocator(),
                                           type,
                                           sizes,
                                           flags,
                                           shared.getScratchAlignment());
}

std::uint32_t triangleCountOf(const RayTracingTriangles& run)
{
    const auto corners = run.indices.isValid() ? run.indexCount : run.vertexCount;
    return static_cast<std::uint32_t>(corners / 3);
}

const VulkanBufferData* buildInputDataOf(const BufferRange& range)
{
    if (!range.isValid())
        return nullptr;

    const auto* data =
        static_cast<const VulkanBufferData*>(range.buffer->nativeBuffer());
    return data != nullptr && data->buffer != VK_NULL_HANDLE ? data : nullptr;
}

VkDeviceAddress buildInputAddress(const BufferRange& range)
{
    const auto* data = buildInputDataOf(range);

    if (data == nullptr)
        return 0;

    return vulkanBufferAddress(getVulkanShared().getDevice(), data->buffer)
           + static_cast<VkDeviceAddress>(range.offset);
}

// The shape alone, as the sizes query takes it, or (`addressed`) with the
// addresses of the buffers it is read from, as a build takes it.
VkAccelerationStructureGeometryKHR describeTriangles(const RayTracingTriangles& run,
                                                     bool addressed)
{
    VkAccelerationStructureGeometryKHR geometry = {};
    geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;

    // A candidate loop that saw a triangle twice would test it twice.
    geometry.flags = run.opaque
                         ? VK_GEOMETRY_OPAQUE_BIT_KHR
                         : VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR;

    auto& triangles = geometry.geometry.triangles;
    triangles.sType =
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
    triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    triangles.vertexStride = static_cast<VkDeviceSize>(run.vertexStride);
    triangles.maxVertex = static_cast<std::uint32_t>(run.vertexCount - 1);
    triangles.indexType = VK_INDEX_TYPE_NONE_KHR;

    if (run.indices.isValid())
        triangles.indexType = run.indexFormat == IndexFormat::UInt16
                                  ? VK_INDEX_TYPE_UINT16
                                  : VK_INDEX_TYPE_UINT32;

    if (!addressed)
        return geometry;

    triangles.vertexData.deviceAddress = buildInputAddress(run.vertices);

    if (run.indices.isValid())
        triangles.indexData.deviceAddress = buildInputAddress(run.indices);

    return geometry;
}

VkAccelerationStructureGeometryKHR describeInstances(VkDeviceAddress instances)
{
    VkAccelerationStructureGeometryKHR geometry = {};
    geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    geometry.geometry.instances.sType =
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    geometry.geometry.instances.data.deviceAddress = instances;
    return geometry;
}

// No facing flag: Vulkan makes front a triangle that is clockwise seen from
// the ray's origin in a left-handed space ("Ray Face Culling"), which is
// counter-clockwise in eacp's right-handed object space - eacp's convention.
// VK_GEOMETRY_INSTANCE_TRIANGLE_FLIP_FACING_BIT_KHR would invert it.
VkAccelerationStructureInstanceKHR
    toVulkanInstance(const AccelerationStructureInstance& instance)
{
    VkAccelerationStructureInstanceKHR native = {};

    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 4; ++column)
            native.transform.matrix[row][column] =
                instance.transform.at(column, row);

    native.instanceCustomIndex = instance.id & 0xffffffu;
    native.mask = instance.mask & 0xffu;
    native.instanceShaderBindingTableRecordOffset = 0;
    native.flags = 0;
    native.accelerationStructureReference = instance.geometry->gpuAddress();
    return native;
}

// A build inside a render pass instance is illegal, as a copy is.
CommandContext* recordingForBuild(void* recording)
{
    auto* commands = static_cast<CommandContext*>(recording);

    if (commands == nullptr || commands->buffer == VK_NULL_HANDLE)
        return nullptr;

    if (commands->context != nullptr && commands->context->isRenderPassOpen())
    {
        LOG("Vulkan: an acceleration-structure build while a render pass is "
            "open is dropped; end the pass first");
        return nullptr;
    }

    return commands;
}

VulkanAccelerationStructureData* structureDataOf(void* nativeStructure)
{
    auto* data = static_cast<VulkanAccelerationStructureData*>(nativeStructure);
    return data != nullptr && data->isValid() ? data : nullptr;
}

void recordBuildCommand(
    CommandContext& commands,
    VulkanAccelerationStructureData& data,
    VkAccelerationStructureBuildGeometryInfoKHR build,
    const Vector<VkAccelerationStructureBuildRangeInfoKHR>& ranges,
    bool refit)
{
    build.mode = refit ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR
                       : VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    build.srcAccelerationStructure = refit ? data.structure : VK_NULL_HANDLE;
    build.dstAccelerationStructure = data.structure;
    build.scratchData.deviceAddress = data.scratchAddress;

    const auto* rangeList = ranges.data();

    barrierBeforeAccelerationStructureBuild(commands.buffer);
    vkCmdBuildAccelerationStructuresKHR(commands.buffer, 1, &build, &rangeList);
    barrierAfterAccelerationStructureBuild(commands.buffer);
}
} // namespace

struct BottomLevelAccelerationStructure::Native
{
    ~Native()
    {
        if (context != nullptr)
            releaseVulkanAccelerationStructure(*context, data);
    }

    VulkanContext* context = nullptr;
    VulkanAccelerationStructureData data;
};

struct TopLevelAccelerationStructure::Native
{
    ~Native()
    {
        if (context != nullptr)
            releaseVulkanAccelerationStructure(*context, data);
    }

    VulkanContext* context = nullptr;
    VulkanAccelerationStructureData data;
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

    if (!hasRayQueries(device) || !isValidGeometry(geometry))
        return;

    auto geometries = Vector<VkAccelerationStructureGeometryKHR> {};
    auto counts = Vector<std::uint32_t> {};

    for (const auto& run: geometry)
    {
        geometries.add(describeTriangles(run, false));
        counts.add(triangleCountOf(run));
    }

    impl->context = &getVulkanContext(device);
    impl->data = makeStructure(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                               buildFlagsFor(usage),
                               geometries,
                               counts);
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
    return impl->data.isValid();
}

// A VulkanAccelerationStructureData, as Buffer::nativeBuffer is a
// VulkanBufferData: the recorder needs the scratch beside the structure.
void* BottomLevelAccelerationStructure::nativeStructure() const
{
    if (!isNativeValid())
        return nullptr;

    return const_cast<VulkanAccelerationStructureData*>(&impl->data);
}

std::uint64_t BottomLevelAccelerationStructure::gpuAddress() const
{
    return isNativeValid() ? impl->data.address : 0;
}

TopLevelAccelerationStructure::TopLevelAccelerationStructure(
    Device& device, int capacity, AccelerationStructureUsage usage)
    : instanceCapacity(capacity)
    , structureUsage(usage)
{
    adoptComputeFallback(device);

    if (!hasRayQueries(device) || capacity <= 0)
        return;

    auto geometries = Vector<VkAccelerationStructureGeometryKHR> {};
    geometries.add(describeInstances(0));

    auto counts = Vector<std::uint32_t> {};
    counts.add(static_cast<std::uint32_t>(capacity));

    impl->context = &getVulkanContext(device);
    impl->data = makeStructure(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
                               buildFlagsFor(usage),
                               geometries,
                               counts);
}

TopLevelAccelerationStructure::~TopLevelAccelerationStructure() = default;

bool TopLevelAccelerationStructure::isNativeValid() const
{
    return impl->data.isValid();
}

void* TopLevelAccelerationStructure::nativeStructure() const
{
    if (!isNativeValid())
        return nullptr;

    return const_cast<VulkanAccelerationStructureData*>(&impl->data);
}

std::uint64_t TopLevelAccelerationStructure::gpuAddress() const
{
    return isNativeValid() ? impl->data.address : 0;
}

void recordBuild(void* recording,
                 BottomLevelAccelerationStructure& structure,
                 bool refit)
{
    auto* commands = recordingForBuild(recording);
    auto* data = structureDataOf(structure.nativeStructure());

    if (commands == nullptr || data == nullptr)
        return;

    auto geometries = Vector<VkAccelerationStructureGeometryKHR> {};
    auto ranges = Vector<VkAccelerationStructureBuildRangeInfoKHR> {};

    for (const auto& run: structure.geometry())
    {
        if (buildInputDataOf(run.vertices) == nullptr
            || (run.indices.isValid() && buildInputDataOf(run.indices) == nullptr))
        {
            LOG("Vulkan: a bottom-level acceleration structure's buffer has no "
                "storage any more; build ignored");
            return;
        }

        geometries.add(describeTriangles(run, true));

        auto range = VkAccelerationStructureBuildRangeInfoKHR {};
        range.primitiveCount = triangleCountOf(run);
        ranges.add(range);
    }

    recordBuildCommand(*commands,
                       *data,
                       describeBuild(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                                     data->flags,
                                     geometries),
                       ranges,
                       refit);

    structure.markBuilt();
}

void recordBuild(void* recording,
                 TopLevelAccelerationStructure& structure,
                 std::span<const AccelerationStructureInstance> instances,
                 bool refit)
{
    auto* commands = recordingForBuild(recording);
    auto* data = structureDataOf(structure.nativeStructure());

    if (commands == nullptr || data == nullptr)
        return;

    // At least one instance's room, an empty scene's build still naming an
    // address.
    const auto count = static_cast<int>(instances.size());
    const auto bytes = sizeof(VkAccelerationStructureInstanceKHR)
                       * (std::size_t) std::max(count, 1);
    auto upload = commands->context->allocateUpload(*commands, bytes);

    if (!upload.isValid())
    {
        LOG("Vulkan: no room for a top-level acceleration structure's "
            "instances; build ignored");
        return;
    }

    for (auto index = 0; index < count; ++index)
    {
        const auto native = toVulkanInstance(instances[(std::size_t) index]);
        std::memcpy(upload.mapped + index * sizeof(native), &native, sizeof(native));
    }

    const auto instanceAddress =
        vulkanBufferAddress(commands->context->getDevice(), upload.buffer)
        + upload.offset;

    auto geometries = Vector<VkAccelerationStructureGeometryKHR> {};
    geometries.add(describeInstances(instanceAddress));

    auto ranges = Vector<VkAccelerationStructureBuildRangeInfoKHR> {};
    auto range = VkAccelerationStructureBuildRangeInfoKHR {};
    range.primitiveCount = static_cast<std::uint32_t>(count);
    ranges.add(range);

    recordBuildCommand(*commands,
                       *data,
                       describeBuild(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
                                     data->flags,
                                     geometries),
                       ranges,
                       refit);

    structure.noteBuild(instances, refit);
}
} // namespace eacp::GPU
