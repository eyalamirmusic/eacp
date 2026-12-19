#pragma once

#include <volk.h>

#include <vk_mem_alloc.h>

// Only called where VulkanShared::supportsRayQueries() is true.

namespace eacp::GPU
{
class VulkanContext;

// Device-local memory a build names by address.
struct VulkanAddressedBuffer
{
    bool isValid() const { return buffer != VK_NULL_HANDLE; }

    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VkDeviceAddress address = 0;
};

// `usage` plus SHADER_DEVICE_ADDRESS. Invalid where it could not be made.
VulkanAddressedBuffer makeVulkanAddressedBuffer(VkDevice device,
                                                VmaAllocator allocator,
                                                VkDeviceSize bytes,
                                                VkBufferUsageFlags usage);

void destroyVulkanAddressedBuffer(VmaAllocator allocator,
                                  VulkanAddressedBuffer& buffer);

VkDeviceAddress vulkanBufferAddress(VkDevice device, VkBuffer buffer);

// What the acceleration structures' nativeStructure() points to. Owns its
// storage and scratch.
struct VulkanAccelerationStructureData
{
    bool isValid() const { return structure != VK_NULL_HANDLE && scratch.isValid(); }

    VkAccelerationStructureKHR structure = VK_NULL_HANDLE;
    VkDeviceAddress address = 0;
    VulkanAddressedBuffer storage;

    VulkanAddressedBuffer scratch;
    VkDeviceAddress scratchAddress = 0;

    VkBuildAccelerationStructureFlagsKHR flags = 0;
};

// `scratchAlignment` is VulkanShared::getScratchAlignment. Invalid, with
// nothing left allocated, where any part failed.
VulkanAccelerationStructureData makeVulkanAccelerationStructure(
    VkDevice device,
    VmaAllocator allocator,
    VkAccelerationStructureTypeKHR type,
    const VkAccelerationStructureBuildSizesInfoKHR& sizes,
    VkBuildAccelerationStructureFlagsKHR flags,
    VkDeviceSize scratchAlignment);

// At once: only when nothing still reads it.
void destroyVulkanAccelerationStructure(VkDevice device,
                                        VmaAllocator allocator,
                                        VulkanAccelerationStructureData& data);

// Deferred until no recording can still name it.
void releaseVulkanAccelerationStructure(VulkanContext& context,
                                        VulkanAccelerationStructureData& data);

void barrierBeforeAccelerationStructureBuild(VkCommandBuffer commandBuffer);

void barrierAfterAccelerationStructureBuild(VkCommandBuffer commandBuffer);

// `info` has to outlive the vkUpdateDescriptorSets call.
void pointAtAccelerationStructure(VkWriteDescriptorSet& write,
                                  VkWriteDescriptorSetAccelerationStructureKHR& info,
                                  const VkAccelerationStructureKHR& structure);
} // namespace eacp::GPU
