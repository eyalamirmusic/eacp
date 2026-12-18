#pragma once

#include <volk.h>

#include <vk_mem_alloc.h>

// What the acceleration structures (RayTracing/AccelerationStructure-Linux.cpp)
// and the placeholder scene a pass binds to an empty slot share: memory with a
// device address, the structures themselves and the barriers either side of a
// build. Only called where VulkanShared::supportsRayQueries() is true.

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

// What BottomLevelAccelerationStructure::nativeStructure() and
// TopLevelAccelerationStructure::nativeStructure() point to, as
// Buffer::nativeBuffer() points to a VulkanBufferData: the structure, the
// buffer it lives in, and the scratch memory its builds and refits use, which
// it owns. The scratch is sized for the larger of a build and a refit and its
// address is rounded up to minAccelerationStructureScratchOffsetAlignment.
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

// The structure, its storage and its scratch, from the sizes a build of it
// needs, the scratch address rounded to `scratchAlignment`
// (VulkanShared::getScratchAlignment). Invalid, with nothing left allocated,
// where any of them failed.
VulkanAccelerationStructureData makeVulkanAccelerationStructure(
    VkDevice device,
    VmaAllocator allocator,
    VkAccelerationStructureTypeKHR type,
    const VkAccelerationStructureBuildSizesInfoKHR& sizes,
    VkBuildAccelerationStructureFlagsKHR flags,
    VkDeviceSize scratchAlignment);

// At once: the caller knows nothing still reads it.
void destroyVulkanAccelerationStructure(VkDevice device,
                                        VmaAllocator allocator,
                                        VulkanAccelerationStructureData& data);

// Through the context's deferred release, a recording possibly still naming it.
void releaseVulkanAccelerationStructure(VulkanContext& context,
                                        VulkanAccelerationStructureData& data);

// Orders everything recorded or submitted before - the copies, kernels, draws
// and earlier builds that wrote a build's inputs, and every pass that traced
// the structure about to be overwritten - ahead of the build.
void barrierBeforeAccelerationStructureBuild(VkCommandBuffer commandBuffer);

// Makes the build visible to a later build (a top level over this bottom one,
// or a refit) and to every shader stage that traces it, and orders whatever
// comes later and writes the build's inputs behind the build's reads.
void barrierAfterAccelerationStructureBuild(VkCommandBuffer commandBuffer);

// Points a descriptor write (makeDescriptorWrite with
// VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR) at one structure, through
// `info`, which has to outlive the vkUpdateDescriptorSets call.
void pointAtAccelerationStructure(VkWriteDescriptorSet& write,
                                  VkWriteDescriptorSetAccelerationStructureKHR& info,
                                  const VkAccelerationStructureKHR& structure);
} // namespace eacp::GPU
