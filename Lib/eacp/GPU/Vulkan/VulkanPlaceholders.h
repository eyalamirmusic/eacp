#pragma once

#include "VulkanAccelerationStructures.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Containers.h>

#include <volk.h>

#include <vk_mem_alloc.h>

#include <cstdint>
#include <optional>

namespace eacp::GPU
{
struct VulkanTextureBindings;

// The image a texture slot's SPIR-V declares (OpTypeImage).
struct VulkanImageShape
{
    VkImageViewType viewType = VK_IMAGE_VIEW_TYPE_2D;

    // The declared storage format, a depth format for a shadow sampler, else
    // one of the declared component type.
    VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;

    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;

    bool operator==(const VulkanImageShape&) const = default;
};

// Zeroed descriptors for declared slots nothing was bound to, one set per
// device. A shape the device cannot make is logged and its slot left empty.
class VulkanPlaceholders
{
public:
    // Every submission that clears a placeholder takes this lock.
    explicit VulkanPlaceholders(Threads::Mutex& queueMutexToUse)
        : queueMutex(queueMutexToUse)
    {
    }

    struct Target
    {
        VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
        VkDevice device = VK_NULL_HANDLE;
        VmaAllocator allocator = nullptr;
        VkQueue queue = VK_NULL_HANDLE;
        std::uint32_t queueFamily = 0;
    };

    // Records and waits for one submission that clears the buffers.
    bool create(const Target& where,
                const VkPhysicalDeviceLimits& limits,
                const VkPhysicalDeviceFeatures& enabledFeatures);

    void destroy();

    // A shape seen for the first time costs one submission, waited on.
    void fill(VulkanTextureBindings& bindings,
              VkSampler sampler,
              VkSampler compareSampler);

    VkDescriptorBufferInfo storageBuffer() const;

    // For a UNIFORM_BUFFER_DYNAMIC binding, at dynamic offset zero.
    VkDescriptorBufferInfo uniformBuffer() const;

    // An empty top-level structure, built and waited for. Call after create(),
    // only on a device with ray queries.
    bool createAccelerationStructure(VkDeviceSize scratchAlignment);

    // Null on a device without ray queries.
    const VkAccelerationStructureKHR& accelerationStructure() const
    {
        return emptyScene.structure;
    }

private:
    struct Image
    {
        VulkanImageShape shape;
        bool isStorage = false;
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        VkImageView view = VK_NULL_HANDLE;
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    };

    struct Buffer
    {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        VkDeviceSize size = 0;
    };

    // Nothing where the device cannot make the shape.
    std::optional<Image> findOrMakeImage(const VulkanImageShape& shape,
                                         bool isStorage);

    // The image made, or one with a null view where the device cannot make it.
    Image makeImage(const VulkanImageShape& shape, bool isStorage);

    bool canMake(const VulkanImageShape& shape, bool isStorage) const;
    bool createImageAndView(Image& image);
    bool clearImage(const Image& image);
    void destroyImage(Image& image) const;
    bool clearBuffers();
    void destroyBuffer(Buffer& buffer) const;

    template <typename Record>
    bool submitAndWait(const Record& record);

    Threads::Mutex& queueMutex;
    Target target;
    bool canMakeCubeArrays = false;

    Threads::Mutex imagesMutex;
    Vector<Image> images;

    Buffer storage;
    Buffer uniform;

    VulkanAccelerationStructureData emptyScene;
};
} // namespace eacp::GPU
