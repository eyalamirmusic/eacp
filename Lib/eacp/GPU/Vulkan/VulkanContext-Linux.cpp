#include "../Common.h"

#include "VulkanContext.h"
#include "VulkanLegacySync.h"
#include "VulkanSurface.h"
#include "VulkanTypes.h"

#include "../Codegen/UniformLayout.h"
#include "../Spirv/SpirvCompiler.h"

#include <eacp/Core/App/Shutdown.h>
#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/ThreadUtils.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/FilePath.h>
#include <eacp/Core/Utils/Singleton.h>
#include <eacp/Core/Utils/Strings.h>

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <unistd.h>

namespace eacp::GPU
{
namespace
{
// Sized so a recording of a few hundred dispatches never allocates mid-frame.
constexpr std::size_t vulkanConstantPageBytes = 64 * 1024;

// A frame uses well under a megabyte, so one chunk is made and refilled.
constexpr std::size_t vulkanUploadChunkBytes = 1024 * 1024;

// A dispatch takes one set: dispatches per recording before a second pool.
constexpr std::uint32_t vulkanSetsPerDescriptorPool = 64;

// A descriptor range shorter than the block the shader declares is a validation
// error, and the CPU packs the block to its widest member instead.
constexpr auto vulkanUniformBlockRounding =
    static_cast<std::size_t>(std140BlockAlignment);

std::size_t roundUpTo(std::size_t value, std::size_t alignment)
{
    return alignment == 0 ? value : (value + alignment - 1) / alignment * alignment;
}

// EACP_VK_SOFTWARE=1 takes a CPU device over the hardware one.
bool prefersSoftwareDevice()
{
    return getEnvFlag("EACP_VK_SOFTWARE");
}

// EACP_VK_RENDER_PASSES=1 runs a 1.3 device on the render-pass path a 1.1 one takes.
bool forcesRenderPasses()
{
    return getEnvFlag("EACP_VK_RENDER_PASSES");
}

// EACP_VK_LEGACY_SYNC=1 runs a synchronization2 device on the vkCmdPipelineBarrier
// path a device without the extension takes.
bool forcesLegacySync()
{
    return getEnvFlag("EACP_VK_LEGACY_SYNC");
}

// EACP_VK_QUIRKS=1 sets every DriverQuirks flag without asking, so the routes
// around them run on any device.
bool forcesDriverQuirks()
{
    return getEnvFlag("EACP_VK_QUIRKS");
}

// EACP_VK_LAVAPIPE_RAY_QUERIES=1 trusts lavapipe's ray queries on narrow
// subgroups anyway, to see whether a newer Mesa still crashes building them.
bool trustsLavapipeRayQueries()
{
    return getEnvFlag("EACP_VK_LAVAPIPE_RAY_QUERIES");
}

// EACP_VK_VALIDATION=1 turns on the validation layer and a logging messenger.
bool wantsValidation()
{
    return getEnvFlag("EACP_VK_VALIDATION");
}

// $XDG_CACHE_HOME/eacp, and $HOME/.cache/eacp where the first is unset. Empty
// when neither is, which turns the pipeline cache off rather than guessing.
std::string vulkanCacheDirectory()
{
    if constexpr (Platform::isAndroid())
    {
        const auto cache = FilePath::cacheDirectory();
        return cache.empty() ? std::string {} : (cache / "eacp").str();
    }

    const auto xdg = getEnvValue("XDG_CACHE_HOME");

    if (!xdg.empty())
        return xdg + "/eacp";

    const auto home = getEnvValue("HOME");

    if (home.empty())
        return {};

    return home + "/.cache/eacp";
}

// Keyed by the driver's own cache UUID, so a driver update writes a new file
// rather than fighting over one.
std::string vulkanPipelineCachePath(const VkPhysicalDeviceProperties& forProperties)
{
    const auto directory = vulkanCacheDirectory();

    if (directory.empty())
        return {};

    return directory + "/pipelines-"
           + Strings::toHex(forProperties.pipelineCacheUUID) + ".bin";
}

Vector<std::byte> readFileBytes(const std::string& path)
{
    auto blob = Vector<std::byte> {};

    if (path.empty())
        return blob;

    auto in = std::ifstream {path, std::ios::binary | std::ios::ate};

    if (!in.is_open())
        return blob;

    const auto size = static_cast<long long>(in.tellg());

    if (size <= 0)
        return blob;

    blob.resize(static_cast<int>(size));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(blob.data()),
            static_cast<std::streamsize>(size));

    if (!in.good())
        blob.clear();

    return blob;
}

// Written beside the target and renamed onto it, so a reader never sees half a
// cache - and named for this process, so two of them do not share the temporary.
void writeFileAtomically(const std::string& path, const Vector<std::byte>& blob)
{
    if (path.empty() || blob.empty())
        return;

    auto error = std::error_code {};
    std::filesystem::create_directories(std::filesystem::path {path}.parent_path(),
                                        error);

    const auto temporary = path + "." + std::to_string(getpid()) + ".tmp";

    {
        auto out = std::ofstream {temporary, std::ios::binary | std::ios::trunc};

        if (!out.is_open())
            return;

        out.write(reinterpret_cast<const char*>(blob.data()),
                  static_cast<std::streamsize>(blob.size()));
        out.close();

        if (!out.good())
        {
            std::filesystem::remove(temporary, error);
            return;
        }
    }

    std::filesystem::rename(temporary, path, error);

    if (error)
        std::filesystem::remove(temporary, error);
}

// A cache written by another device, or by a driver that has since been
// updated, is data this one cannot read: the header carries what it was for.
bool pipelineCacheHeaderMatches(const Vector<std::byte>& blob,
                                const VkPhysicalDeviceProperties& forProperties)
{
    VkPipelineCacheHeaderVersionOne header = {};

    if (blob.size() < static_cast<int>(sizeof(header)))
        return false;

    std::memcpy(&header, blob.data(), sizeof(header));

    return header.headerSize == sizeof(header)
           && header.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE
           && header.vendorID == forProperties.vendorID
           && header.deviceID == forProperties.deviceID
           && std::memcmp(header.pipelineCacheUUID,
                          forProperties.pipelineCacheUUID,
                          VK_UUID_SIZE)
                  == 0;
}

// The spec requires sample zero in both masks; this only catches a driver that
// offers no depth resolve at all.
bool queryDepthResolvesBySampleZero(VkPhysicalDevice physical)
{
    VkPhysicalDeviceDepthStencilResolveProperties resolve = {};
    resolve.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_STENCIL_RESOLVE_PROPERTIES;

    VkPhysicalDeviceProperties2 all = {};
    all.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    all.pNext = &resolve;

    vkGetPhysicalDeviceProperties2(physical, &all);

    const auto sampleZero = VkResolveModeFlags {VK_RESOLVE_MODE_SAMPLE_ZERO_BIT};

    return (resolve.supportedDepthResolveModes & sampleZero) != 0
           && (resolve.supportedStencilResolveModes & sampleZero) != 0;
}

int deviceRank(VkPhysicalDeviceType type)
{
    switch (type)
    {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
            return 4;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
            return 3;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
            return 2;
        case VK_PHYSICAL_DEVICE_TYPE_CPU:
            return 1;
        default:
            return 0;
    }
}

bool hasInstanceLayer(const char* name)
{
    auto count = std::uint32_t {0};
    vkEnumerateInstanceLayerProperties(&count, nullptr);

    auto layers = Vector<VkLayerProperties> {};
    layers.resize(static_cast<int>(count));
    vkEnumerateInstanceLayerProperties(&count, layers.data());

    for (const auto& layer: layers)
        if (std::strcmp(layer.layerName, name) == 0)
            return true;

    return false;
}

bool hasInstanceExtension(const char* name)
{
    auto count = std::uint32_t {0};
    vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);

    auto extensions = Vector<VkExtensionProperties> {};
    extensions.resize(static_cast<int>(count));
    vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data());

    for (const auto& extension: extensions)
        if (std::strcmp(extension.extensionName, name) == 0)
            return true;

    return false;
}

bool hasDeviceExtension(VkPhysicalDevice candidate, const char* name)
{
    auto count = std::uint32_t {0};
    vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, nullptr);

    auto extensions = Vector<VkExtensionProperties> {};
    extensions.resize(static_cast<int>(count));
    vkEnumerateDeviceExtensionProperties(
        candidate, nullptr, &count, extensions.data());

    for (const auto& extension: extensions)
        if (std::strcmp(extension.extensionName, name) == 0)
            return true;

    return false;
}

VKAPI_ATTR VkBool32 VKAPI_CALL
    vulkanDebugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT,
                        VkDebugUtilsMessageTypeFlagsEXT,
                        const VkDebugUtilsMessengerCallbackDataEXT* data,
                        void*)
{
    if (data != nullptr && data->pMessage != nullptr)
        LOG("Vulkan: ", data->pMessage);

    // True would abort the call being validated.
    return VK_FALSE;
}

// The floor the backend is written against - Vulkan 1.3 core, or 1.1 with
// extensions - and synchronization2, which it uses where a device has it.
struct DeviceCapabilities
{
    bool timelineSemaphore = false;
    bool renderingOrRenderPass2 = false;
    bool shaderStorageImageWriteWithoutFormat = false;

    bool synchronization2 = false;

    // Empty when the floor is met.
    Vector<std::string> describeMissingFloor() const
    {
        auto missing = Vector<std::string> {};

        if (!timelineSemaphore)
            missing.add("timeline semaphores");

        if (!renderingOrRenderPass2)
        {
            missing.add("dynamic rendering or VK_KHR_create_renderpass2 with "
                        "VK_KHR_depth_stencil_resolve");
        }

        if (!shaderStorageImageWriteWithoutFormat)
            missing.add("format-less storage image writes");

        return missing;
    }

    bool meetsFloor() const { return describeMissingFloor().empty(); }
};

bool reachesCoreFloor(std::uint32_t apiVersion)
{
    return apiVersion >= VK_API_VERSION_1_3;
}

DeviceCapabilities probeCoreCapabilities(VkPhysicalDevice candidate)
{
    VkPhysicalDeviceVulkan13Features features13 = {};
    features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;

    VkPhysicalDeviceVulkan12Features features12 = {};
    features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    features12.pNext = &features13;

    VkPhysicalDeviceFeatures2 features = {};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext = &features12;

    vkGetPhysicalDeviceFeatures2(candidate, &features);

    auto capabilities = DeviceCapabilities {};
    capabilities.timelineSemaphore = features12.timelineSemaphore == VK_TRUE;
    capabilities.renderingOrRenderPass2 = features13.dynamicRendering == VK_TRUE;
    capabilities.shaderStorageImageWriteWithoutFormat =
        features.features.shaderStorageImageWriteWithoutFormat == VK_TRUE;
    capabilities.synchronization2 = features13.synchronization2 == VK_TRUE;

    return capabilities;
}

// A feature struct is only filled in for an extension the device offers, so
// each is chained only behind its extension.
DeviceCapabilities probeExtensionCapabilities(VkPhysicalDevice candidate)
{
    const auto hasTimeline =
        hasDeviceExtension(candidate, VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME);
    const auto hasSynchronization2 =
        hasDeviceExtension(candidate, VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME);

    VkPhysicalDeviceFeatures2 features = {};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;

    const auto chain = [&features](auto& feature)
    {
        feature.pNext = features.pNext;
        features.pNext = &feature;
    };

    VkPhysicalDeviceTimelineSemaphoreFeaturesKHR timeline = {};
    timeline.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES_KHR;

    VkPhysicalDeviceSynchronization2FeaturesKHR synchronization2 = {};
    synchronization2.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR;

    if (hasTimeline)
        chain(timeline);

    if (hasSynchronization2)
        chain(synchronization2);

    vkGetPhysicalDeviceFeatures2(candidate, &features);

    auto capabilities = DeviceCapabilities {};
    capabilities.timelineSemaphore = timeline.timelineSemaphore == VK_TRUE;
    capabilities.renderingOrRenderPass2 =
        hasDeviceExtension(candidate, VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME)
        && hasDeviceExtension(candidate,
                              VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME);
    capabilities.shaderStorageImageWriteWithoutFormat =
        features.features.shaderStorageImageWriteWithoutFormat == VK_TRUE;
    capabilities.synchronization2 = synchronization2.synchronization2 == VK_TRUE;

    return capabilities;
}

DeviceCapabilities probeCapabilities(VkPhysicalDevice candidate,
                                     std::uint32_t apiVersion)
{
    if (reachesCoreFloor(apiVersion))
        return probeCoreCapabilities(candidate);

    return probeExtensionCapabilities(candidate);
}

bool probeDrawIndirectCount(VkPhysicalDevice candidate, bool coreFloor)
{
    if (!coreFloor)
        return hasDeviceExtension(candidate,
                                  VK_KHR_DRAW_INDIRECT_COUNT_EXTENSION_NAME);

    VkPhysicalDeviceVulkan12Features features12 = {};
    features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;

    VkPhysicalDeviceFeatures2 features = {};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext = &features12;

    vkGetPhysicalDeviceFeatures2(candidate, &features);

    return features12.drawIndirectCount == VK_TRUE;
}

// glslang writes gl_Layer from a vertex shader as the ShaderLayer capability
// at SPIR-V 1.5 and up, which is the core floor's shaderOutputLayer, and as
// SPV_EXT_shader_viewport_index_layer below it, which is the extension.
bool probeLayeredRendering(VkPhysicalDevice candidate, bool coreFloor)
{
    if (!coreFloor)
        return hasDeviceExtension(candidate,
                                  VK_EXT_SHADER_VIEWPORT_INDEX_LAYER_EXTENSION_NAME);

    VkPhysicalDeviceVulkan12Features features12 = {};
    features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;

    VkPhysicalDeviceFeatures2 features = {};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext = &features12;

    vkGetPhysicalDeviceFeatures2(candidate, &features);

    return features12.shaderOutputLayer == VK_TRUE;
}

// f16 arithmetic and f16 storage buffers, which the EDSL's Half needs together:
// a HalfInputBuffer is a float16_t array under GL_EXT_shader_16bit_storage.
// Below 1.2 the arithmetic is VK_KHR_shader_float16_int8's; the 16-bit storage
// feature is core from 1.1 on.
bool probeShaderFloat16(VkPhysicalDevice candidate, bool coreFloor)
{
    if (!coreFloor
        && !hasDeviceExtension(candidate, VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME))
        return false;

    VkPhysicalDeviceShaderFloat16Int8Features float16 = {};
    float16.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES;

    VkPhysicalDevice16BitStorageFeatures storage16 = {};
    storage16.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES;
    storage16.pNext = &float16;

    VkPhysicalDeviceFeatures2 features = {};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext = &storage16;

    vkGetPhysicalDeviceFeatures2(candidate, &features);

    return float16.shaderFloat16 == VK_TRUE
           && storage16.storageBuffer16BitAccess == VK_TRUE;
}

constexpr const char* rayQueryExtensions[] = {
    VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
    VK_KHR_RAY_QUERY_EXTENSION_NAME,
    VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME};

// What VK_KHR_acceleration_structure needs below Vulkan 1.2, where neither is
// core.
constexpr const char* rayQueryExtensionsBelowFloor[] = {
    VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME,
    VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME};

bool hasDeviceExtensions(VkPhysicalDevice candidate,
                         std::span<const char* const> names)
{
    return std::ranges::all_of(names,
                               [candidate](const char* name)
                               { return hasDeviceExtension(candidate, name); });
}

// A ray query is SPIR-V 1.4 (SPV_KHR_ray_query), so below the core floor the
// device has to have taken the 1.4 target. The buffer-address feature struct
// is the core one, which is the extension's under another name.
bool probeRayQueries(VkPhysicalDevice candidate,
                     bool coreFloor,
                     Spirv::Target target)
{
    if (!hasDeviceExtensions(candidate, rayQueryExtensions))
        return false;

    if (!coreFloor
        && (target != Spirv::Target::vulkan11Spirv14
            || !hasDeviceExtensions(candidate, rayQueryExtensionsBelowFloor)))
        return false;

    VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration = {};
    acceleration.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;

    VkPhysicalDeviceRayQueryFeaturesKHR rayQuery = {};
    rayQuery.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    rayQuery.pNext = &acceleration;

    VkPhysicalDeviceBufferDeviceAddressFeatures addresses = {};
    addresses.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
    addresses.pNext = &rayQuery;

    VkPhysicalDeviceFeatures2 features = {};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext = &addresses;

    vkGetPhysicalDeviceFeatures2(candidate, &features);

    return acceleration.accelerationStructure == VK_TRUE
           && rayQuery.rayQuery == VK_TRUE
           && addresses.bufferDeviceAddress == VK_TRUE;
}

bool offersDriverProperties(VkPhysicalDevice candidate, std::uint32_t apiVersion)
{
    return apiVersion >= VK_API_VERSION_1_2
           || hasDeviceExtension(candidate, VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME);
}

// The subgroup width lavapipe's acceleration-structure build assumes.
constexpr std::uint32_t lavapipeBuildSubgroupSize = 8;

// Mesa's lavapipe sorts a build's primitives with a radix sort configured for
// 8-wide subgroups (lvp_radix_sort_config, subgroup_size_log2 = 3), while
// llvmpipe's subgroup size is lp_native_vector_width / 32: 8 with AVX2, but 4
// with aarch64's 128-bit NEON, where the sort's scatter crashes in
// vkCmdBuildAccelerationStructuresKHR. Seen on Mesa 25.2.8, 26.2.6 and
// 26.2.7, with no fixed release yet; once there is one, gate on the Mesa
// version in driverInfo here. LP_NATIVE_VECTOR_WIDTH=256 widens the
// subgroups, which this then lets through.
bool detectsNarrowSubgroupBuildCrash(VkPhysicalDevice candidate,
                                     std::uint32_t apiVersion)
{
    if (trustsLavapipeRayQueries() || !offersDriverProperties(candidate, apiVersion))
        return false;

    VkPhysicalDeviceDriverProperties driver = {};
    driver.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;

    VkPhysicalDeviceSubgroupProperties subgroup = {};
    subgroup.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
    subgroup.pNext = &driver;

    VkPhysicalDeviceProperties2 all = {};
    all.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    all.pNext = &subgroup;

    vkGetPhysicalDeviceProperties2(candidate, &all);

    return driver.driverID == VK_DRIVER_ID_MESA_LLVMPIPE
           && subgroup.subgroupSize < lavapipeBuildSubgroupSize;
}

DriverQuirks probeDriverQuirks(VkPhysicalDevice candidate, std::uint32_t apiVersion)
{
    auto quirks = DriverQuirks {};
    quirks.accelerationBuildsAssumeWideSubgroups =
        forcesDriverQuirks()
        || detectsNarrowSubgroupBuildCrash(candidate, apiVersion);
    return quirks;
}

VkDeviceSize queryScratchAlignment(VkPhysicalDevice physical)
{
    VkPhysicalDeviceAccelerationStructurePropertiesKHR acceleration = {};
    acceleration.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;

    VkPhysicalDeviceProperties2 all = {};
    all.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    all.pNext = &acceleration;

    vkGetPhysicalDeviceProperties2(physical, &all);

    return std::max<VkDeviceSize>(
        acceleration.minAccelerationStructureScratchOffsetAlignment, 1);
}

// The buffer-address call is the extension's below the core floor.
bool loadRayQueryEntryPoints(bool coreFloor)
{
    if (!coreFloor)
        vkGetBufferDeviceAddress = vkGetBufferDeviceAddressKHR;

    return vkGetBufferDeviceAddress != nullptr
           && vkCreateAccelerationStructureKHR != nullptr
           && vkDestroyAccelerationStructureKHR != nullptr
           && vkGetAccelerationStructureBuildSizesKHR != nullptr
           && vkGetAccelerationStructureDeviceAddressKHR != nullptr
           && vkCmdBuildAccelerationStructuresKHR != nullptr;
}

bool aliasDrawIndirectCount()
{
    vkCmdDrawIndirectCount = vkCmdDrawIndirectCountKHR;
    vkCmdDrawIndexedIndirectCount = vkCmdDrawIndexedIndirectCountKHR;

    return vkCmdDrawIndirectCount != nullptr
           && vkCmdDrawIndexedIndirectCount != nullptr;
}

// VK_KHR_spirv_1_4 needs VK_KHR_shader_float_controls below 1.2.
bool offersSpirv14(VkPhysicalDevice candidate)
{
    return hasDeviceExtension(candidate, VK_KHR_SPIRV_1_4_EXTENSION_NAME)
           && hasDeviceExtension(candidate,
                                 VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME);
}

// The KHR structures and flags are the core ones; only the entry points differ.
// The synchronization2 three are null on a device without the extension.
bool aliasExtensionEntryPoints(bool withSynchronization2)
{
    vkWaitSemaphores = vkWaitSemaphoresKHR;
    vkGetSemaphoreCounterValue = vkGetSemaphoreCounterValueKHR;
    vkCreateRenderPass2 = vkCreateRenderPass2KHR;

    if (withSynchronization2)
    {
        vkCmdPipelineBarrier2 = vkCmdPipelineBarrier2KHR;
        vkCmdWriteTimestamp2 = vkCmdWriteTimestamp2KHR;
        vkQueueSubmit2 = vkQueueSubmit2KHR;
    }

    const auto synchronization2Loaded =
        !withSynchronization2
        || (vkCmdPipelineBarrier2 != nullptr && vkCmdWriteTimestamp2 != nullptr
            && vkQueueSubmit2 != nullptr);

    return synchronization2Loaded && vkWaitSemaphores != nullptr
           && vkGetSemaphoreCounterValue != nullptr
           && vkCreateRenderPass2 != nullptr;
}

std::string apiVersionText(std::uint32_t version)
{
    return std::to_string(VK_API_VERSION_MAJOR(version)) + "."
           + std::to_string(VK_API_VERSION_MINOR(version));
}

int findQueueFamily(VkPhysicalDevice candidate)
{
    auto count = std::uint32_t {0};
    vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, nullptr);

    auto families = Vector<VkQueueFamilyProperties> {};
    families.resize(static_cast<int>(count));
    vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, families.data());

    auto fallback = -1;

    for (auto index = 0; index < families.size(); ++index)
    {
        const auto flags = families[index].queueFlags;

        if ((flags & VK_QUEUE_GRAPHICS_BIT) != 0
            && (flags & VK_QUEUE_COMPUTE_BIT) != 0)
            return index;

        if (fallback < 0 && (flags & VK_QUEUE_COMPUTE_BIT) != 0)
            fallback = index;
    }

    return fallback;
}

bool familyWritesTimestamps(VkPhysicalDevice candidate, std::uint32_t family)
{
    auto count = std::uint32_t {0};
    vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, nullptr);

    auto families = Vector<VkQueueFamilyProperties> {};
    families.resize(static_cast<int>(count));
    vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, families.data());

    if (static_cast<int>(family) >= families.size())
        return false;

    return families[static_cast<int>(family)].timestampValidBits > 0;
}

void addLayoutBinding(Vector<VkDescriptorSetLayoutBinding>& bindings,
                      int binding,
                      VkDescriptorType type,
                      VkShaderStageFlags stages)
{
    VkDescriptorSetLayoutBinding entry = {};
    entry.binding = static_cast<std::uint32_t>(binding);
    entry.descriptorType = type;
    entry.descriptorCount = 1;
    entry.stageFlags = stages;

    bindings.add(entry);
}

// Fully bound: every slot a pipeline uses is written at each bind, with a
// placeholder where the app bound nothing.
bool makePipelineLayouts(VkDevice device,
                         const Vector<VkDescriptorSetLayoutBinding>& bindings,
                         PipelineLayouts& layouts)
{
    VkDescriptorSetLayoutCreateInfo layoutInfo = {};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = static_cast<std::uint32_t>(bindings.size());
    layoutInfo.pBindings = bindings.data();

    if (vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layouts.setLayout)
        != VK_SUCCESS)
        return false;

    VkPipelineLayoutCreateInfo pipelineInfo = {};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineInfo.setLayoutCount = 1;
    pipelineInfo.pSetLayouts = &layouts.setLayout;

    if (vkCreatePipelineLayout(
            device, &pipelineInfo, nullptr, &layouts.pipelineLayout)
        == VK_SUCCESS)
        return true;

    vkDestroyDescriptorSetLayout(device, layouts.setLayout, nullptr);
    layouts.setLayout = VK_NULL_HANDLE;

    return false;
}

VkSampler makeSampler(VkDevice device, int index)
{
    const auto sampling = samplingConfiguration(index);
    const auto linear = sampling.filter == TextureFilter::Linear;
    const auto repeat = sampling.addressMode == TextureAddressMode::Repeat;

    const auto filter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    const auto address = repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT
                                : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;

    VkSamplerCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    info.magFilter = filter;
    info.minFilter = filter;
    info.mipmapMode =
        linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.addressModeU = address;
    info.addressModeV = address;
    info.addressModeW = address;
    info.maxLod = VK_LOD_CLAMP_NONE;
    info.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;

    if (sampling.compare == TextureCompare::LessEqual)
    {
        info.compareEnable = VK_TRUE;
        info.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    }

    auto sampler = VkSampler {VK_NULL_HANDLE};

    if (vkCreateSampler(device, &info, nullptr, &sampler) != VK_SUCCESS)
        return VK_NULL_HANDLE;

    return sampler;
}
} // namespace

void CommandContext::rewindUploads()
{
    FencedPools::rewind(uploads, uploadCursor);
}

bool VulkanShared::supportsSamplerAnisotropy() const
{
    return features.samplerAnisotropy == VK_TRUE;
}

bool VulkanShared::supportsMultiDrawIndirect() const
{
    return features.multiDrawIndirect == VK_TRUE;
}

bool VulkanShared::supportsIndirectCount() const
{
    return indirectCountSupported;
}

bool VulkanShared::supportsPreciseOcclusionQueries() const
{
    return features.occlusionQueryPrecise == VK_TRUE;
}

bool VulkanShared::supportsLayeredRendering() const
{
    return layeredRenderingSupported;
}

bool VulkanShared::supportsShaderFloat16() const
{
    return shaderFloat16Supported;
}

bool VulkanShared::supportsSampleRateShading() const
{
    return features.sampleRateShading == VK_TRUE;
}

VkBufferUsageFlags VulkanShared::getBuildInputUsage() const
{
    if (!rayQueriesSupported)
        return 0;

    return VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT
           | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
}

void VulkanShared::fillPlaceholders(VulkanTextureBindings& bindings)
{
    if (!isValid())
        return;

    auto comparing = TextureSampling {};
    comparing.compare = TextureCompare::LessEqual;

    placeholders.fill(bindings, getSampler({}), getSampler(comparing));
}

VkSampler VulkanShared::getSampler(const TextureSampling& sampling) const
{
    if (device == VK_NULL_HANDLE)
        return VK_NULL_HANDLE;

    return samplers[samplingIndex(sampling)];
}

VulkanShared::VulkanShared()
{
    createAll();
}

VulkanShared::~VulkanShared()
{
    if (allocator != nullptr)
    {
        placeholders.destroy();
        vmaDestroyAllocator(allocator);
    }

    if (device != VK_NULL_HANDLE)
    {
        savePipelineCache();

        if (pipelineCache != VK_NULL_HANDLE)
            vkDestroyPipelineCache(device, pipelineCache, nullptr);

        for (auto& sampler: samplers)
            if (sampler != VK_NULL_HANDLE)
                vkDestroySampler(device, sampler, nullptr);

        for (const auto& layouts: {computeLayouts, renderLayouts})
        {
            if (layouts.pipelineLayout != VK_NULL_HANDLE)
                vkDestroyPipelineLayout(device, layouts.pipelineLayout, nullptr);

            if (layouts.setLayout != VK_NULL_HANDLE)
                vkDestroyDescriptorSetLayout(device, layouts.setLayout, nullptr);
        }

        renderPasses.destroyAll(device);

        vkDestroyDevice(device, nullptr);
    }

    if (instance != VK_NULL_HANDLE)
    {
        if (messenger != VK_NULL_HANDLE)
            vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);

        vkDestroyInstance(instance, nullptr);
    }
}

void VulkanShared::createAll()
{
    // volkInitialize dlopens libvulkan.so.1.
    if (volkInitialize() != VK_SUCCESS)
        return;

    if (!createInstance())
        return;

    createDebugMessenger();

    if (!selectPhysicalDevice() || !createDevice() || !createAllocator()
        || !createComputeLayouts() || !createRenderLayouts())
    {
        return;
    }

    const auto placeholderTarget = VulkanPlaceholders::Target {
        physicalDevice, device, allocator, queue, queueFamily};
    placeholdersReady =
        placeholders.create(placeholderTarget, properties.limits, features);

    if (!placeholdersReady)
    {
        LOG("Vulkan: the placeholder descriptors could not be created");
        return;
    }

    if (rayQueriesSupported
        && !placeholders.createAccelerationStructure(scratchAlignment))
    {
        LOG("Vulkan: the placeholder acceleration structure could not be built; "
            "ray queries are off");
        rayQueriesSupported = false;
    }

    createPipelineCache();

    for (auto index = 0; index < samplingConfigurations; ++index)
    {
        samplers[index] = makeSampler(device, index);

        if (samplers[index] == VK_NULL_HANDLE)
            LOG("Vulkan: sampler ", index, " could not be created");
    }

    // The 90 ms glslang spends on its symbol tables, kept out of the first frame.
    Spirv::warmUp();
}

bool VulkanShared::createInstance()
{
    // The loader's version caps what apiVersion may ask for. A 1.0 loader has no
    // vkEnumerateInstanceVersion at all, which under volk is a null pointer.
    auto loaderVersion = std::uint32_t {0};

    if (vkEnumerateInstanceVersion == nullptr
        || vkEnumerateInstanceVersion(&loaderVersion) != VK_SUCCESS
        || loaderVersion < VK_API_VERSION_1_1)
    {
        LOG("Vulkan: the loader is below 1.1; no device will be created");
        return false;
    }

    VkApplicationInfo application = {};
    application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application.pApplicationName = "eacp";
    application.pEngineName = "eacp";
    // A device below this still works under it; the device's own version is
    // what bounds what may be called on it.
    application.apiVersion = std::min(loaderVersion, VK_API_VERSION_1_3);

    auto layers = Vector<const char*> {};
    auto extensions = Vector<const char*> {};

    if (wantsValidation())
    {
        if (hasInstanceLayer("VK_LAYER_KHRONOS_validation"))
            layers.add("VK_LAYER_KHRONOS_validation");
        else
            LOG("Vulkan: EACP_VK_VALIDATION is set but the layer is not "
                "installed");

        if (hasInstanceExtension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME))
            extensions.add(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

    // Asked for rather than required: a headless ICD offers none of them. The
    // window systems are independent - a driver may carry any of them.
    auto windowSystemsOffered = Vector<const char*> {};

    for (const auto* name: windowSystemSurfaceExtensions())
        if (hasInstanceExtension(name))
            windowSystemsOffered.add(name);

    const auto surfaceOffered = hasInstanceExtension(VK_KHR_SURFACE_EXTENSION_NAME)
                                && !windowSystemsOffered.empty();

    if (surfaceOffered)
    {
        extensions.add(VK_KHR_SURFACE_EXTENSION_NAME);

        for (const auto* name: windowSystemsOffered)
            extensions.add(name);
    }

    VkInstanceCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    info.pApplicationInfo = &application;
    info.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    info.ppEnabledLayerNames = layers.data();
    info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();

    if (vkCreateInstance(&info, nullptr, &instance) != VK_SUCCESS)
        return false;

    surfaceExtensionsEnabled = surfaceOffered;

    volkLoadInstanceOnly(instance);
    return true;
}

void VulkanShared::createDebugMessenger()
{
    if (!wantsValidation() || vkCreateDebugUtilsMessengerEXT == nullptr)
        return;

    VkDebugUtilsMessengerCreateInfoEXT info = {};
    info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT
                           | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT
                       | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
                       | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    info.pfnUserCallback = vulkanDebugCallback;

    vkCreateDebugUtilsMessengerEXT(instance, &info, nullptr, &messenger);
}

bool VulkanShared::selectPhysicalDevice()
{
    auto count = std::uint32_t {0};
    vkEnumeratePhysicalDevices(instance, &count, nullptr);

    if (count == 0)
        return false;

    auto candidates = Vector<VkPhysicalDevice> {};
    candidates.resize(static_cast<int>(count));
    vkEnumeratePhysicalDevices(instance, &count, candidates.data());

    const auto preferSoftware = prefersSoftwareDevice();

    auto best = VkPhysicalDevice {VK_NULL_HANDLE};
    auto bestRank = -1;
    auto capabilities = DeviceCapabilities {};

    for (auto candidate: candidates)
    {
        VkPhysicalDeviceProperties candidateProperties = {};
        vkGetPhysicalDeviceProperties(candidate, &candidateProperties);

        if (candidateProperties.apiVersion < VK_API_VERSION_1_1)
        {
            LOG("Vulkan: ",
                candidateProperties.deviceName,
                " offers API ",
                apiVersionText(candidateProperties.apiVersion),
                "; eacp needs 1.1, so it is skipped");
            continue;
        }

        const auto candidateCapabilities =
            probeCapabilities(candidate, candidateProperties.apiVersion);

        if (!candidateCapabilities.meetsFloor())
        {
            LOG("Vulkan: ",
                candidateProperties.deviceName,
                " (API ",
                apiVersionText(candidateProperties.apiVersion),
                ") lacks ",
                Strings::join(candidateCapabilities.describeMissingFloor(), ", "),
                ", so it is skipped");
            continue;
        }

        if (findQueueFamily(candidate) < 0)
            continue;

        const auto isSoftware =
            candidateProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;

        // Inverts the order rather than filtering, so a real GPU is still found.
        const auto rank =
            preferSoftware
                ? (isSoftware ? 5 : deviceRank(candidateProperties.deviceType))
                : deviceRank(candidateProperties.deviceType);

        if (rank > bestRank)
        {
            bestRank = rank;
            best = candidate;
            properties = candidateProperties;
            capabilities = candidateCapabilities;
        }
    }

    if (best == VK_NULL_HANDLE)
        return false;

    physicalDevice = best;
    queueFamily = static_cast<std::uint32_t>(findQueueFamily(physicalDevice));
    adapterName = properties.deviceName;

    vkGetPhysicalDeviceFeatures(physicalDevice, &features);

    timestampsSupported = properties.limits.timestampComputeAndGraphics == VK_TRUE
                          && familyWritesTimestamps(physicalDevice, queueFamily);

    depthResolvesBySampleZero = queryDepthResolvesBySampleZero(physicalDevice);

    coreFloor = reachesCoreFloor(properties.apiVersion);
    renderPassPath = !coreFloor || forcesRenderPasses();
    indirectCountSupported = probeDrawIndirectCount(physicalDevice, coreFloor);
    layeredRenderingSupported = probeLayeredRendering(physicalDevice, coreFloor);
    shaderFloat16Supported = probeShaderFloat16(physicalDevice, coreFloor);
    synchronization2Path = capabilities.synchronization2 && !forcesLegacySync();

    if (coreFloor)
        spirvTarget = Spirv::Target::vulkan13Spirv16;
    else if (offersSpirv14(physicalDevice))
        spirvTarget = Spirv::Target::vulkan11Spirv14;
    else
        spirvTarget = Spirv::Target::vulkan11Spirv13;

    rayQueriesSupported = probeRayQueries(physicalDevice, coreFloor, spirvTarget);
    quirks = probeDriverQuirks(physicalDevice, properties.apiVersion);

    if (rayQueriesSupported && quirks.accelerationBuildsAssumeWideSubgroups)
    {
        LOG("Vulkan: this driver's acceleration-structure builds are not "
            "trusted (lavapipe's crash on subgroups narrower than 8); tracing "
            "takes the compute fallback");
        rayQueriesSupported = false;
    }

    if (rayQueriesSupported)
        scratchAlignment = queryScratchAlignment(physicalDevice);

    LOG("Vulkan: ",
        adapterName,
        " (API ",
        apiVersionText(properties.apiVersion),
        coreFloor ? ", core 1.3" : ", 1.3 features through extensions",
        renderPassPath ? ", render passes)" : ", dynamic rendering)");

    return true;
}

bool VulkanShared::createDevice()
{
    const auto priority = 1.0f;

    VkDeviceQueueCreateInfo queueInfo = {};
    queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queueInfo.queueFamilyIndex = queueFamily;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;

    // f16 storage, chained on either path where probeShaderFloat16 found it;
    // the arithmetic is Vulkan 1.2's shaderFloat16 on the core floor and the
    // extension's structure below it, which may not sit beside the 1.2 one.
    VkPhysicalDevice16BitStorageFeatures storage16 = {};
    storage16.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES;
    storage16.storageBuffer16BitAccess = VK_TRUE;

    VkPhysicalDeviceShaderFloat16Int8Features float16 = {};
    float16.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES;
    float16.shaderFloat16 = VK_TRUE;

    // Exactly what selectPhysicalDevice found and chose to use, plus demotion:
    // every 1.3 device has it, and glslang lowers GLSL's discard to it when
    // targeting SPIR-V 1.6.
    VkPhysicalDeviceVulkan13Features features13 = {};
    features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    features13.synchronization2 = synchronization2Path ? VK_TRUE : VK_FALSE;
    features13.dynamicRendering = VK_TRUE;
    features13.shaderDemoteToHelperInvocation = VK_TRUE;

    VkPhysicalDeviceVulkan12Features features12 = {};
    features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    features12.timelineSemaphore = VK_TRUE;
    features12.drawIndirectCount = indirectCountSupported ? VK_TRUE : VK_FALSE;
    features12.shaderOutputLayer = layeredRenderingSupported ? VK_TRUE : VK_FALSE;
    features12.shaderFloat16 = shaderFloat16Supported ? VK_TRUE : VK_FALSE;
    features12.bufferDeviceAddress = rayQueriesSupported ? VK_TRUE : VK_FALSE;

    // Ray queries, chained on either path where probeRayQueries found them;
    // the buffer addresses are Vulkan 1.2's feature on the core floor and the
    // extension's structure below it.
    VkPhysicalDeviceAccelerationStructureFeaturesKHR accelerationFeatures = {};
    accelerationFeatures.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
    accelerationFeatures.accelerationStructure = VK_TRUE;

    VkPhysicalDeviceRayQueryFeaturesKHR rayQueryFeatures = {};
    rayQueryFeatures.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    rayQueryFeatures.rayQuery = VK_TRUE;

    VkPhysicalDeviceBufferDeviceAddressFeatures addressFeatures = {};
    addressFeatures.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
    addressFeatures.bufferDeviceAddress = VK_TRUE;

    VkPhysicalDeviceFeatures2 enabled = {};
    enabled.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    enabled.features.shaderStorageImageWriteWithoutFormat = VK_TRUE;
    enabled.features.samplerAnisotropy = features.samplerAnisotropy;
    enabled.features.imageCubeArray = features.imageCubeArray;
    enabled.features.independentBlend = features.independentBlend;
    enabled.features.multiDrawIndirect = features.multiDrawIndirect;
    enabled.features.drawIndirectFirstInstance = features.drawIndirectFirstInstance;
    enabled.features.occlusionQueryPrecise = features.occlusionQueryPrecise;
    enabled.features.depthBiasClamp = features.depthBiasClamp;
    enabled.features.sampleRateShading = features.sampleRateShading;
    enabled.features.shaderStorageImageExtendedFormats =
        features.shaderStorageImageExtendedFormats;

    VkPhysicalDeviceTimelineSemaphoreFeaturesKHR timelineFeatures = {};
    timelineFeatures.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES_KHR;
    timelineFeatures.timelineSemaphore = VK_TRUE;

    VkPhysicalDeviceSynchronization2FeaturesKHR synchronization2 = {};
    synchronization2.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR;
    synchronization2.synchronization2 = VK_TRUE;

    const auto chain = [&enabled](auto& feature)
    {
        feature.pNext = enabled.pNext;
        enabled.pNext = &feature;
    };

    // Absent rather than fatal; GPUView then stays on the off-screen path.
    auto extensions = Vector<const char*> {};

    if (shaderFloat16Supported)
        chain(storage16);

    if (coreFloor)
    {
        chain(features13);
        chain(features12);
    }
    else
    {
        extensions.add(VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME);
        extensions.add(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME);
        extensions.add(VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME);
        chain(timelineFeatures);

        if (synchronization2Path)
        {
            extensions.add(VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME);
            chain(synchronization2);
        }

        if (spirvTarget == Spirv::Target::vulkan11Spirv14)
        {
            extensions.add(VK_KHR_SPIRV_1_4_EXTENSION_NAME);
            extensions.add(VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME);
        }

        if (indirectCountSupported)
            extensions.add(VK_KHR_DRAW_INDIRECT_COUNT_EXTENSION_NAME);

        if (layeredRenderingSupported)
            extensions.add(VK_EXT_SHADER_VIEWPORT_INDEX_LAYER_EXTENSION_NAME);

        if (shaderFloat16Supported)
        {
            extensions.add(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME);
            chain(float16);
        }

        if (rayQueriesSupported)
        {
            for (const auto* name: rayQueryExtensionsBelowFloor)
                extensions.add(name);

            chain(addressFeatures);
        }
    }

    if (rayQueriesSupported)
    {
        for (const auto* name: rayQueryExtensions)
            extensions.add(name);

        chain(accelerationFeatures);
        chain(rayQueryFeatures);
    }

    const auto swapchainOffered =
        surfaceExtensionsEnabled
        && hasDeviceExtension(physicalDevice, VK_KHR_SWAPCHAIN_EXTENSION_NAME);

    if (swapchainOffered)
        extensions.add(VK_KHR_SWAPCHAIN_EXTENSION_NAME);

    VkDeviceCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    info.pNext = &enabled;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queueInfo;
    info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();

    if (vkCreateDevice(physicalDevice, &info, nullptr, &device) != VK_SUCCESS)
    {
        device = VK_NULL_HANDLE;
        return false;
    }

    presentationSupported = swapchainOffered;

    // One device in the process, so the dispatch table can be volk's global one.
    volkLoadDevice(device);

    if (!coreFloor && !aliasExtensionEntryPoints(synchronization2Path))
    {
        LOG("Vulkan: ", adapterName, " did not load its extension entry points");
        vkDestroyDevice(device, nullptr);
        device = VK_NULL_HANDLE;
        return false;
    }

    if (!coreFloor && indirectCountSupported)
        indirectCountSupported = aliasDrawIndirectCount();

    if (rayQueriesSupported && !loadRayQueryEntryPoints(coreFloor))
    {
        LOG("Vulkan: ",
            adapterName,
            " did not load its ray-query entry points; ray queries are off");
        rayQueriesSupported = false;
    }

    LOG("Vulkan: ray queries ", rayQueriesSupported ? "on" : "off");

    if (synchronization2Path)
        LOG("Vulkan: synchronization2 barriers");
    else
        LOG("Vulkan: legacy barriers (no synchronization2)");

    if (!synchronization2Path)
        installLegacySynchronization();

    vkGetDeviceQueue(device, queueFamily, 0, &queue);

    return queue != VK_NULL_HANDLE;
}

bool VulkanShared::createAllocator()
{
    // No symbols to link against under VK_NO_PROTOTYPES.
    VmaVulkanFunctions functions = {};
    functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;

    VmaAllocatorCreateInfo info = {};
    info.vulkanApiVersion = coreFloor ? VK_API_VERSION_1_3 : VK_API_VERSION_1_1;
    info.instance = instance;
    info.physicalDevice = physicalDevice;
    info.device = device;
    info.pVulkanFunctions = &functions;

    if (rayQueriesSupported)
        info.flags |= VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;

    return vmaCreateAllocator(&info, &allocator) == VK_SUCCESS;
}

PipelineLayouts makeComputeLayouts(VkDevice device,
                                   int bufferSlots,
                                   const VulkanTextureBindings& textures,
                                   std::uint32_t accelerationStructureSlots)
{
    // Laid out exactly as Codegen/ShaderBindings.h prints it. Only the texture
    // slots the module declares get a binding, at the type declared, and a
    // buffer slot it declares an acceleration structure at holds one.
    auto layouts = PipelineLayouts {};

    auto bindings = Vector<VkDescriptorSetLayoutBinding> {};

    const auto addBinding = [&](int binding, VkDescriptorType type)
    { addLayoutBinding(bindings, binding, type, VK_SHADER_STAGE_COMPUTE_BIT); };

    for (auto slot = 0; slot < bufferSlots; ++slot)
        addBinding(vulkanComputeBufferBinding(slot),
                   bufferSlotDescriptorType(accelerationStructureSlots, slot));

    for (auto slot = 0; slot < maxComputeTextureSlots; ++slot)
        if (textures.has(slot))
            addBinding(vulkanComputeTextureBinding(slot), textures.typeAt(slot));

    addBinding(vulkanComputeUniformBinding,
               VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC);

    if (!makePipelineLayouts(device, bindings, layouts))
        return {};

    return layouts;
}

PipelineLayouts makeRenderLayouts(VkDevice device,
                                  std::uint32_t accelerationStructureSlots)
{
    // Laid out exactly as Codegen/ShaderBindings.h prints it for a render shader.
    // Not immutable samplers: the sampler travels in the descriptor write.
    auto layouts = PipelineLayouts {};
    auto bindings = Vector<VkDescriptorSetLayoutBinding> {};

    const auto addBinding = [&](int binding, VkDescriptorType type)
    {
        addLayoutBinding(bindings,
                         binding,
                         type,
                         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT);
    };

    addBinding(vulkanUniformBinding, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC);

    for (auto slot = 0; slot < RenderPass::maxStageTextureSlots; ++slot)
        addBinding(vulkanTextureBinding(slot),
                   VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);

    for (auto slot = 0; slot < maxBufferSlots; ++slot)
        addBinding(vulkanBufferBinding(slot),
                   bufferSlotDescriptorType(accelerationStructureSlots, slot));

    if (!makePipelineLayouts(device, bindings, layouts))
        return {};

    return layouts;
}

bool VulkanShared::createRenderLayouts()
{
    // The layout every render pipeline that declares no acceleration
    // structure binds through.
    renderLayouts = makeRenderLayouts(device, 0);

    return renderLayouts.isValid();
}

bool VulkanShared::createComputeLayouts()
{
    // The layout every kernel that declares no texture binds through.
    computeLayouts = makeComputeLayouts(
        device, vulkanComputeBufferSlots(properties.limits), {}, 0);

    return computeLayouts.isValid();
}

void VulkanShared::createPipelineCache()
{
    const auto blob = readFileBytes(vulkanPipelineCachePath(properties));

    VkPipelineCacheCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;

    if (pipelineCacheHeaderMatches(blob, properties))
    {
        info.initialDataSize = static_cast<std::size_t>(blob.size());
        info.pInitialData = blob.data();
    }

    if (vkCreatePipelineCache(device, &info, nullptr, &pipelineCache) != VK_SUCCESS)
        pipelineCache = VK_NULL_HANDLE;
}

void VulkanShared::savePipelineCache() const
{
    if (pipelineCache == VK_NULL_HANDLE)
        return;

    auto bytes = std::size_t {0};

    if (vkGetPipelineCacheData(device, pipelineCache, &bytes, nullptr) != VK_SUCCESS
        || bytes == 0)
        return;

    auto blob = Vector<std::byte> {};
    blob.resize(static_cast<int>(bytes));

    if (vkGetPipelineCacheData(device, pipelineCache, &bytes, blob.data())
        != VK_SUCCESS)
        return;

    writeFileAtomically(vulkanPipelineCachePath(properties), blob);
}

namespace
{
void savePipelineCacheAtExit()
{
    getVulkanShared().savePipelineCache();
}
} // namespace

// Never destroyed: a GPU view closed after main returns - from an exit handler,
// or by a static built before it - still reaches the device after every
// function-local static made since is gone. The pipeline cache its destructor
// would have saved is saved by an exit handler registered as it is built, so
// it runs exactly where that destructor did; a pipeline built after it, from an
// exit handler registered earlier, is used but not kept.
VulkanShared& getVulkanShared()
{
    static auto& shared = []() -> VulkanShared&
    {
        auto& created = Singleton::getImmortal<VulkanShared>();
        std::atexit(savePipelineCacheAtExit);
        return created;
    }();

    return shared;
}

VulkanContext::VulkanContext()
    : owningThreadId(Threads::currentThreadId())
{
    createAll();
}

VulkanContext::~VulkanContext()
{
    if (isValid())
        waitIdle();

    releaseAll();
}

void VulkanContext::createAll()
{
    auto& shared = getVulkanShared();

    if (!shared.isValid())
        return;

    VkSemaphoreTypeCreateInfo type = {};
    type.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
    type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    type.initialValue = 0;

    VkSemaphoreCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    info.pNext = &type;

    if (vkCreateSemaphore(shared.getDevice(), &info, nullptr, &timeline)
        != VK_SUCCESS)
        timeline = VK_NULL_HANDLE;
}

void VulkanContext::releaseAll()
{
    auto vulkanDevice = getVulkanShared().getDevice();

    if (vulkanDevice == VK_NULL_HANDLE)
        return;

    // waitIdle has run, so nothing the GPU still reads is among these.
    for (auto& entry: retired)
        entry.destroy();

    retired.clear();

    for (auto& page: constantPages)
        vmaDestroyBuffer(getAllocator(), page.buffer.buffer, page.buffer.allocation);

    constantPages.clear();

    destroyPool(staging);
    destroyPool(readback);

    for (auto& commands: pool)
    {
        for (auto& chunk: commands->uploads)
            vmaDestroyBuffer(getAllocator(), chunk.buffer, chunk.allocation);

        for (auto descriptorPool: commands->descriptorPools)
            vkDestroyDescriptorPool(vulkanDevice, descriptorPool, nullptr);

        if (commands->pool != VK_NULL_HANDLE)
            vkDestroyCommandPool(vulkanDevice, commands->pool, nullptr);
    }

    openRecording = nullptr;
    pool.clear();
    available.clear();

    if (timeline != VK_NULL_HANDLE)
        vkDestroySemaphore(vulkanDevice, timeline, nullptr);

    timeline = VK_NULL_HANDLE;
}

void VulkanContext::destroyPool(Vector<PooledBuffer>& buffers)
{
    for (auto& slot: buffers)
        vmaDestroyBuffer(getAllocator(), slot.buffer.buffer, slot.buffer.allocation);

    buffers.clear();
}

void VulkanContext::assertOwningThread() const
{
    const auto onOwningThread = mainThreadOwned
                                    ? Threads::isMainThread()
                                    : Threads::currentThreadId() == owningThreadId;

    assert(onOwningThread
           && "eacp: a GPU::Device belongs to the thread that made it - give "
              "each thread its own");

    (void) onOwningThread;
}

CommandContext* VulkanContext::acquire()
{
    assertOwningThread();

    if (!isValid())
        return nullptr;

    purgeRetired();

    auto vulkanDevice = getDevice();

    auto recycled =
        std::find_if(available.begin(),
                     available.end(),
                     [this](CommandContext* candidate)
                     { return hasCompleted(candidate->completionValue); });

    CommandContext* commands = nullptr;

    if (recycled != available.end())
    {
        commands = *recycled;
        available.erase(recycled);

        // Resetting the pool, not the buffer, returns the command memory.
        vkResetCommandPool(vulkanDevice, commands->pool, 0);
        commands->rewindUploads();

        for (auto descriptorPool: commands->descriptorPools)
            vkResetDescriptorPool(vulkanDevice, descriptorPool, 0);

        commands->descriptorCursor = 0;
    }
    else
    {
        auto fresh = makeOwned<CommandContext>();

        VkCommandPoolCreateInfo poolInfo = {};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        poolInfo.queueFamilyIndex = getVulkanShared().getQueueFamily();

        if (vkCreateCommandPool(vulkanDevice, &poolInfo, nullptr, &fresh->pool)
            != VK_SUCCESS)
            return nullptr;

        VkCommandBufferAllocateInfo bufferInfo = {};
        bufferInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        bufferInfo.commandPool = fresh->pool;
        bufferInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        bufferInfo.commandBufferCount = 1;

        if (vkAllocateCommandBuffers(vulkanDevice, &bufferInfo, &fresh->buffer)
            != VK_SUCCESS)
        {
            vkDestroyCommandPool(vulkanDevice, fresh->pool, nullptr);
            return nullptr;
        }

        commands = fresh.get();
        pool.add(std::move(fresh));
    }

    VkCommandBufferBeginInfo begin = {};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    if (vkBeginCommandBuffer(commands->buffer, &begin) != VK_SUCCESS)
    {
        available.push_back(commands);
        return nullptr;
    }

    commands->context = this;
    commands->completionValue = 0;
    commands->recordingId = ++recordingCounter;

    recordDeferredSettles(*commands);
    return commands;
}

void VulkanContext::deferImageSettle(VulkanTextureData& data)
{
    pendingSettles.add(&data);
}

void VulkanContext::cancelImageSettle(VulkanTextureData& data)
{
    pendingSettles.removeAllMatches(&data);

    for (auto& recording: pool)
        recording->settledImages.removeAllMatches(&data);
}

void VulkanContext::recordDeferredSettles(CommandContext& commands)
{
    for (auto* data: pendingSettles)
    {
        transitionTextureForUse(commands.buffer, *data, data->restingUse());
        commands.settledImages.add(data);
    }

    pendingSettles.clear();
}

// A recording that never runs leaves its images in UNDEFINED, so the tracking
// the barrier advanced goes back and the transition is owed again.
void VulkanContext::requeueDeferredSettles(CommandContext& commands)
{
    for (auto* data: commands.settledImages)
    {
        data->use = {};
        pendingSettles.add(data);
    }

    commands.settledImages.clear();
}

std::uint64_t VulkanContext::submit(CommandContext* commands, const SubmitSync& sync)
{
    assertOwningThread();

    if (commands == nullptr || !isValid())
        return 0;

    // One global barrier ends every recording, which is what makes the
    // per-recording tracking in transitionForUse correct.
    VkMemoryBarrier2 barrier = {};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.dstAccessMask =
        VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;

    VkDependencyInfo dependency = {};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;

    vkCmdPipelineBarrier2(commands->buffer, &dependency);

    if (vkEndCommandBuffer(commands->buffer) != VK_SUCCESS)
    {
        // Nothing reached the GPU, so the slots are free at once.
        reportFailedRecording();
        returnStaging(*commands, 0);
        returnConstantPages(*commands, 0);
        requeueDeferredSettles(*commands);
        available.push_back(commands);
        return 0;
    }

    const auto value = nextValue++;

    VkCommandBufferSubmitInfo bufferInfo = {};
    bufferInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    bufferInfo.commandBuffer = commands->buffer;

    VkSemaphoreSubmitInfo signals[2] = {};
    signals[0].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signals[0].semaphore = timeline;
    signals[0].value = value;
    signals[0].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

    auto signalCount = std::uint32_t {1};

    if (sync.signal != VK_NULL_HANDLE)
    {
        signals[signalCount].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        signals[signalCount].semaphore = sync.signal;
        signals[signalCount].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        ++signalCount;
    }

    // Waited on at COLOR_ATTACHMENT_OUTPUT, which imageAcquired also names as its
    // source stage, so the first transition cannot overtake the acquire.
    VkSemaphoreSubmitInfo wait = {};
    wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    wait.semaphore = sync.wait;
    wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

    VkSubmitInfo2 submitInfo = {};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submitInfo.commandBufferInfoCount = 1;
    submitInfo.pCommandBufferInfos = &bufferInfo;
    submitInfo.signalSemaphoreInfoCount = signalCount;
    submitInfo.pSignalSemaphoreInfos = signals;

    if (sync.wait != VK_NULL_HANDLE)
    {
        submitInfo.waitSemaphoreInfoCount = 1;
        submitInfo.pWaitSemaphoreInfos = &wait;
    }

    {
        auto lock = Threads::ScopedLock {getVulkanShared().getQueueMutex()};

        if (vkQueueSubmit2(getQueue(), 1, &submitInfo, VK_NULL_HANDLE) != VK_SUCCESS)
        {
            returnStaging(*commands, 0);
            returnConstantPages(*commands, 0);
            requeueDeferredSettles(*commands);
            available.push_back(commands);
            return 0;
        }
    }

    commands->settledImages.clear();
    ++submissions;
    commands->completionValue = value;
    lastSubmittedValue = value;
    returnStaging(*commands, value);
    returnConstantPages(*commands, value);
    available.push_back(commands);
    return value;
}

void VulkanContext::reportFailedRecording() const
{
    LOG_ONCE("VulkanContext: a recording failed to close and was not submitted");
}

void VulkanContext::discard(CommandContext* commands)
{
    assertOwningThread();

    if (commands == nullptr)
        return;

    vkEndCommandBuffer(commands->buffer);
    returnStaging(*commands, 0);
    returnConstantPages(*commands, 0);
    requeueDeferredSettles(*commands);
    commands->completionValue = 0;
    available.push_back(commands);
}

bool VulkanContext::hasCompleted(std::uint64_t value) const
{
    if (timeline == VK_NULL_HANDLE)
        return true;

    auto current = std::uint64_t {0};

    // A counter that cannot be read is a lost device. Answering "complete" is
    // deliberate: nothing queued will finish, and every waitFor would spin.
    if (vkGetSemaphoreCounterValue(getVulkanShared().getDevice(), timeline, &current)
        != VK_SUCCESS)
        return true;

    return current >= value;
}

void VulkanContext::waitFor(std::uint64_t value)
{
    if (timeline == VK_NULL_HANDLE || value == 0 || hasCompleted(value))
        return;

    VkSemaphoreWaitInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO;
    info.semaphoreCount = 1;
    info.pSemaphores = &timeline;
    info.pValues = &value;

    vkWaitSemaphores(getVulkanShared().getDevice(), &info, UINT64_MAX);
}

// The queue being FIFO, the newest value covers everything submitted.
void VulkanContext::waitIdle()
{
    waitFor(lastSubmittedValue);
}

void VulkanContext::notifyWhenCompleted(std::uint64_t value, Callback done)
{
    if (hasCompleted(value))
    {
        done();
        return;
    }

    pendingCompletions.add({value, std::move(done)});

    if (!completionPoll.has_value())
    {
        completionPoll.emplace([this] { pollCompletions(); }, completionPollHz);
        stopCompletionPollAtShutdown();
    }
}

void VulkanContext::stopCompletionPollAtShutdown()
{
    if (completionPollStopRegistered)
        return;

    completionPollStopRegistered = true;

    Apps::addShutdownCallback(
        [weak = std::weak_ptr {lifetime}]
        {
            if (auto context = weak.lock())
                (*context)->stopCompletionPoll();
        });
}

// The app that waited on these is gone, so they are dropped unresolved.
void VulkanContext::stopCompletionPoll()
{
    completionPollStopRegistered = false;
    completionPoll.reset();
    pendingCompletions.clear();
}

void VulkanContext::pollCompletions()
{
    // The callbacks fire after the list is rebuilt: one may commit more work,
    // appending to it.
    auto ready = Vector<Callback> {};
    auto stillPending = Vector<PendingCompletion> {};

    for (auto& pending: pendingCompletions)
    {
        if (hasCompleted(pending.completionValue))
            ready.add(std::move(pending.done));
        else
            stillPending.add(std::move(pending));
    }

    pendingCompletions = std::move(stillPending);

    if (pendingCompletions.empty())
        completionPoll.reset();

    for (auto& done: ready)
        done();
}

void VulkanContext::deferRelease(Callback destroy)
{
    if (destroy == nullptr)
        return;

    // Unstamped: a recording naming the object may still be open. Stamping with
    // the next submit's value is wrong - an upload's own recording signals first.
    retired.add({std::move(destroy), 0, false});
}

void VulkanContext::deferReleaseBuffer(VkBuffer buffer, VmaAllocation allocation)
{
    if (buffer == VK_NULL_HANDLE)
        return;

    deferRelease([allocator = getAllocator(), buffer, allocation]
                 { vmaDestroyBuffer(allocator, buffer, allocation); });
}

void VulkanContext::purgeRetired()
{
    // Nothing is recording, so everything retired has been submitted and
    // lastSubmittedValue is at or past all of it - the first sound moment.
    if (available.size() == pool.size())
        FencedPools::stampUnstamped(retired, lastSubmittedValue);

    // Each goes as its own value passes; waiting for the timeline to pass
    // everything frees nothing under continuous rendering.
    FencedPools::releaseCompleted(
        retired, *this, [](Retired& entry) { entry.destroy(); });
}

bool VulkanContext::makeHostBuffer(std::size_t bytes,
                                   VkBufferUsageFlags usage,
                                   bool readBack,
                                   VkBuffer& buffer,
                                   VmaAllocation& allocation,
                                   std::byte*& mapped)
{
    if (bytes == 0)
        return false;

    VkBufferCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = bytes;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    // Coherent, so no call site flushes. Cached on the readback side,
    // write-combined memory being far slower to read.
    VmaAllocationCreateInfo allocationInfo = {};
    allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
    allocationInfo.flags =
        VMA_ALLOCATION_CREATE_MAPPED_BIT
        | (readBack ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                    : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    allocationInfo.requiredFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

    if (readBack)
        allocationInfo.preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;

    VmaAllocationInfo result = {};

    if (vmaCreateBuffer(
            getAllocator(), &info, &allocationInfo, &buffer, &allocation, &result)
        != VK_SUCCESS)
        return false;

    mapped = static_cast<std::byte*>(result.pMappedData);

    if (mapped == nullptr)
    {
        vmaDestroyBuffer(getAllocator(), buffer, allocation);
        buffer = VK_NULL_HANDLE;
        allocation = nullptr;
        return false;
    }

    return true;
}

CommandContext::UploadChunk* VulkanContext::uploadRoomFor(CommandContext& commands,
                                                          std::size_t bytes)
{
    return FencedPools::roomFor(commands.uploads,
                                commands.uploadCursor,
                                bytes,
                                vulkanUploadChunkBytes,
                                // A top-level build reads its instances from
                                // here, by address.
                                [this](CommandContext::UploadChunk& chunk)
                                {
                                    return makeHostBuffer(
                                        chunk.capacity,
                                        VK_BUFFER_USAGE_TRANSFER_SRC_BIT
                                            | getVulkanShared().getBuildInputUsage(),
                                        false,
                                        chunk.buffer,
                                        chunk.allocation,
                                        chunk.mapped);
                                });
}

UploadRange VulkanContext::allocateUpload(CommandContext& commands,
                                          std::size_t bytes)
{
    if (bytes == 0)
        return {};

    const auto alignment = std::max<std::size_t>(
        static_cast<std::size_t>(getVulkanShared()
                                     .getProperties()
                                     .limits.optimalBufferCopyOffsetAlignment),
        16);

    const auto aligned = roundUpTo(bytes, alignment);
    auto* chunk = uploadRoomFor(commands, aligned);

    if (chunk == nullptr)
        return {};

    auto range = UploadRange {};
    range.buffer = chunk->buffer;
    range.mapped = chunk->mapped + chunk->used;
    range.offset = static_cast<VkDeviceSize>(chunk->used);

    chunk->used += aligned;

    return range;
}

VulkanContext::ConstantPage* VulkanContext::pageFor(CommandContext& commands,
                                                    std::size_t bytes)
{
    return FencedPools::takePage(constantPages,
                                 commands.constantsTaken,
                                 bytes,
                                 vulkanConstantPageBytes,
                                 *this,
                                 [this](HostBuffer& page, std::size_t pageBytes)
                                 {
                                     return makeHostBuffer(
                                         pageBytes,
                                         VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                         false,
                                         page.buffer,
                                         page.allocation,
                                         page.mapped);
                                 });
}

ConstantRange VulkanContext::uploadConstants(CommandContext& commands,
                                             const void* data,
                                             std::size_t bytes)
{
    if (data == nullptr || bytes == 0)
        return {};

    // The range is the shader's block; the step is where the next may start.
    const auto range = roundUpTo(bytes, vulkanUniformBlockRounding);
    const auto alignment = std::max<std::size_t>(
        static_cast<std::size_t>(getVulkanShared()
                                     .getProperties()
                                     .limits.minUniformBufferOffsetAlignment),
        vulkanUniformBlockRounding);
    const auto step = roundUpTo(range, alignment);

    auto* page = pageFor(commands, step);

    if (page == nullptr)
        return {};

    const auto offset = page->used;
    page->used += step;

    std::memcpy(page->buffer.mapped + offset, data, bytes);

    return {page->buffer.buffer,
            static_cast<VkDeviceSize>(offset),
            static_cast<VkDeviceSize>(range)};
}

VkBuffer VulkanContext::acquirePooled(Vector<PooledBuffer>& buffers,
                                      Vector<int>& taken,
                                      std::size_t bytes,
                                      VkBufferUsageFlags usage,
                                      bool readBack,
                                      std::byte*& mapped)
{
    if (!isValid() || bytes == 0)
        return VK_NULL_HANDLE;

    auto* slot = FencedPools::acquireSlot(
        buffers,
        taken,
        bytes,
        *this,
        [this, usage, readBack](HostBuffer& buffer, std::size_t size)
        {
            return makeHostBuffer(size,
                                  usage,
                                  readBack,
                                  buffer.buffer,
                                  buffer.allocation,
                                  buffer.mapped);
        },
        [this](HostBuffer& buffer)
        { deferReleaseBuffer(buffer.buffer, buffer.allocation); });

    if (slot == nullptr)
        return VK_NULL_HANDLE;

    mapped = slot->buffer.mapped;
    return slot->buffer.buffer;
}

VkBuffer VulkanContext::acquireStagingBuffer(CommandContext& commands,
                                             std::size_t bytes,
                                             std::byte*& mapped)
{
    return acquirePooled(staging,
                         commands.stagingTaken,
                         bytes,
                         VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                         false,
                         mapped);
}

VkBuffer VulkanContext::acquireReadbackBuffer(CommandContext& commands,
                                              std::size_t bytes,
                                              std::byte*& mapped)
{
    return acquirePooled(readback,
                         commands.readbackTaken,
                         bytes,
                         VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                         true,
                         mapped);
}

void VulkanContext::returnStaging(CommandContext& commands, std::uint64_t freeAt)
{
    FencedPools::giveBack(staging, commands.stagingTaken, freeAt);
    FencedPools::giveBack(readback, commands.readbackTaken, freeAt);
}

void VulkanContext::returnConstantPages(CommandContext& commands,
                                        std::uint64_t freeAt)
{
    FencedPools::giveBack(constantPages, commands.constantsTaken, freeAt);
}

VkDescriptorSet VulkanContext::allocateDescriptorSet(CommandContext& commands,
                                                     VkDescriptorSetLayout layout)
{
    if (layout == VK_NULL_HANDLE || !isValid())
        return VK_NULL_HANDLE;

    auto vulkanDevice = getDevice();

    const auto allocateFrom = [&](VkDescriptorPool from) -> VkDescriptorSet
    {
        VkDescriptorSetAllocateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        info.descriptorPool = from;
        info.descriptorSetCount = 1;
        info.pSetLayouts = &layout;

        auto set = VkDescriptorSet {VK_NULL_HANDLE};

        if (vkAllocateDescriptorSets(vulkanDevice, &info, &set) != VK_SUCCESS)
            return VK_NULL_HANDLE;

        return set;
    };

    while (commands.descriptorCursor < commands.descriptorPools.size())
    {
        if (auto set =
                allocateFrom(commands.descriptorPools[commands.descriptorCursor]))
            return set;

        ++commands.descriptorCursor;
    }

    // Every image type at full width, which one a slot takes being per shader.
    // The overcount is headroom, not memory.
    const VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
         vulkanSetsPerDescriptorPool
             * static_cast<std::uint32_t>(maxComputeBufferSlots)},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         vulkanSetsPerDescriptorPool
             * static_cast<std::uint32_t>(RenderPass::maxStageTextureSlots)},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
         vulkanSetsPerDescriptorPool
             * static_cast<std::uint32_t>(maxComputeTextureSlots)},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
         vulkanSetsPerDescriptorPool
             * static_cast<std::uint32_t>(maxComputeTextureSlots)},
        {VK_DESCRIPTOR_TYPE_SAMPLER,
         vulkanSetsPerDescriptorPool
             * static_cast<std::uint32_t>(maxComputeTextureSlots)},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, vulkanSetsPerDescriptorPool},
        {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,
         vulkanSetsPerDescriptorPool * static_cast<std::uint32_t>(maxBufferSlots)}};

    // The last, acceleration structures, only on a device that has them.
    const auto sizeCount =
        std::size(sizes) - (getVulkanShared().supportsRayQueries() ? 0 : 1);

    VkDescriptorPoolCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    info.maxSets = vulkanSetsPerDescriptorPool;
    info.poolSizeCount = static_cast<std::uint32_t>(sizeCount);
    info.pPoolSizes = sizes;

    auto fresh = VkDescriptorPool {VK_NULL_HANDLE};

    if (vkCreateDescriptorPool(vulkanDevice, &info, nullptr, &fresh) != VK_SUCCESS)
        return VK_NULL_HANDLE;

    commands.descriptorPools.add(fresh);
    commands.descriptorCursor = commands.descriptorPools.size() - 1;

    return allocateFrom(fresh);
}
} // namespace eacp::GPU
