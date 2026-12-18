#include "VulkanAccelerationStructures.h"

#include "VulkanContext.h"

#include <algorithm>

namespace eacp::GPU
{
namespace
{
VkDeviceAddress roundUpAddress(VkDeviceAddress address, VkDeviceSize alignment)
{
    if (alignment <= 1)
        return address;

    return (address + alignment - 1) / alignment * alignment;
}

void recordMemoryBarrier(VkCommandBuffer commandBuffer,
                         VkPipelineStageFlags2 sourceStages,
                         VkAccessFlags2 sourceAccess,
                         VkPipelineStageFlags2 destinationStages,
                         VkAccessFlags2 destinationAccess)
{
    VkMemoryBarrier2 barrier = {};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    barrier.srcStageMask = sourceStages;
    barrier.srcAccessMask = sourceAccess;
    barrier.dstStageMask = destinationStages;
    barrier.dstAccessMask = destinationAccess;

    VkDependencyInfo dependency = {};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;

    vkCmdPipelineBarrier2(commandBuffer, &dependency);
}

VulkanAddressedBuffer makeBuildScratch(VkDevice device,
                                       VmaAllocator allocator,
                                       VkDeviceSize bytes,
                                       VkDeviceSize alignment)
{
    return makeVulkanAddressedBuffer(device,
                                     allocator,
                                     std::max<VkDeviceSize>(bytes, 1) + alignment,
                                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
}
} // namespace

VkDeviceAddress vulkanBufferAddress(VkDevice device, VkBuffer buffer)
{
    if (buffer == VK_NULL_HANDLE)
        return 0;

    VkBufferDeviceAddressInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    info.buffer = buffer;

    return vkGetBufferDeviceAddress(device, &info);
}

VulkanAddressedBuffer makeVulkanAddressedBuffer(VkDevice device,
                                                VmaAllocator allocator,
                                                VkDeviceSize bytes,
                                                VkBufferUsageFlags usage)
{
    VkBufferCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = bytes;
    info.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocationInfo = {};
    allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    auto made = VulkanAddressedBuffer {};

    if (vmaCreateBuffer(allocator,
                        &info,
                        &allocationInfo,
                        &made.buffer,
                        &made.allocation,
                        nullptr)
        != VK_SUCCESS)
        return {};

    made.address = vulkanBufferAddress(device, made.buffer);
    return made;
}

void destroyVulkanAddressedBuffer(VmaAllocator allocator,
                                  VulkanAddressedBuffer& buffer)
{
    if (buffer.buffer != VK_NULL_HANDLE)
        vmaDestroyBuffer(allocator, buffer.buffer, buffer.allocation);

    buffer = {};
}

VulkanAccelerationStructureData makeVulkanAccelerationStructure(
    VkDevice device,
    VmaAllocator allocator,
    VkAccelerationStructureTypeKHR type,
    const VkAccelerationStructureBuildSizesInfoKHR& sizes,
    VkBuildAccelerationStructureFlagsKHR flags,
    VkDeviceSize scratchAlignment)
{
    const auto alignment = std::max<VkDeviceSize>(scratchAlignment, 1);
    const auto refittable =
        (flags & VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR) != 0;
    const auto scratchBytes =
        refittable ? std::max(sizes.buildScratchSize, sizes.updateScratchSize)
                   : sizes.buildScratchSize;

    auto data = VulkanAccelerationStructureData {};
    data.flags = flags;
    data.storage = makeVulkanAddressedBuffer(
        device,
        allocator,
        std::max<VkDeviceSize>(sizes.accelerationStructureSize, 256),
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR);
    data.scratch = makeBuildScratch(device, allocator, scratchBytes, alignment);

    if (!data.storage.isValid() || !data.scratch.isValid())
    {
        destroyVulkanAccelerationStructure(device, allocator, data);
        return {};
    }

    data.scratchAddress = roundUpAddress(data.scratch.address, alignment);

    VkAccelerationStructureCreateInfoKHR info = {};
    info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    info.buffer = data.storage.buffer;
    info.size = sizes.accelerationStructureSize;
    info.type = type;

    if (vkCreateAccelerationStructureKHR(device, &info, nullptr, &data.structure)
        != VK_SUCCESS)
    {
        data.structure = VK_NULL_HANDLE;
        destroyVulkanAccelerationStructure(device, allocator, data);
        return {};
    }

    VkAccelerationStructureDeviceAddressInfoKHR addressInfo = {};
    addressInfo.sType =
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
    addressInfo.accelerationStructure = data.structure;
    data.address = vkGetAccelerationStructureDeviceAddressKHR(device, &addressInfo);

    return data;
}

void destroyVulkanAccelerationStructure(VkDevice device,
                                        VmaAllocator allocator,
                                        VulkanAccelerationStructureData& data)
{
    if (data.structure != VK_NULL_HANDLE)
        vkDestroyAccelerationStructureKHR(device, data.structure, nullptr);

    destroyVulkanAddressedBuffer(allocator, data.storage);
    destroyVulkanAddressedBuffer(allocator, data.scratch);
    data = {};
}

void releaseVulkanAccelerationStructure(VulkanContext& context,
                                        VulkanAccelerationStructureData& data)
{
    if (data.structure == VK_NULL_HANDLE && !data.storage.isValid()
        && !data.scratch.isValid())
        return;

    context.deferRelease(
        [device = context.getDevice(), allocator = context.getAllocator(), data]
        {
            auto released = data;
            destroyVulkanAccelerationStructure(device, allocator, released);
        });

    data = {};
}

// Every stage and every write as the first scope: what feeds a build may come
// from a copy, a kernel, a draw or another build, and an earlier pass's ray
// queries read the structure this build overwrites, which only needs the
// execution dependency.
void barrierBeforeAccelerationStructureBuild(VkCommandBuffer commandBuffer)
{
    recordMemoryBarrier(commandBuffer,
                        VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                        VK_ACCESS_2_MEMORY_WRITE_BIT,
                        VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                        VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR
                            | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR
                            | VK_ACCESS_2_SHADER_READ_BIT);
}

// Every stage as the second scope: a later write to a vertex, index or
// instance buffer the build read needs only the execution dependency, and
// every shader stage and the next build read the structure.
void barrierAfterAccelerationStructureBuild(VkCommandBuffer commandBuffer)
{
    recordMemoryBarrier(commandBuffer,
                        VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                        VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
                        VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                        VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR
                            | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR);
}

void pointAtAccelerationStructure(VkWriteDescriptorSet& write,
                                  VkWriteDescriptorSetAccelerationStructureKHR& info,
                                  const VkAccelerationStructureKHR& structure)
{
    info = {};
    info.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
    info.accelerationStructureCount = 1;
    info.pAccelerationStructures = &structure;

    write.pNext = &info;
}
} // namespace eacp::GPU
