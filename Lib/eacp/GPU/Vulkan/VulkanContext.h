#pragma once

#include "../Common/FencedPools.h"
#include "../Spirv/SpirvCompiler.h"
#include "../Texture/Texture.h"
#include "VulkanPlaceholders.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Timer.h>
#include <eacp/Core/Utils/Containers.h>

#include <volk.h>

#include <vk_mem_alloc.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

// VulkanShared is one per process, VulkanContext one per GPU::Device. Nothing
// in a context is synchronized. Not part of GPU.h.

namespace eacp::GPU
{
class Device;
class VulkanContext;
struct VulkanTextureData;
struct VulkanTextureBindings;

// A range of a recording's upload arena, valid until that recording completes.
struct UploadRange
{
    bool isValid() const { return mapped != nullptr; }

    VkBuffer buffer = VK_NULL_HANDLE;
    std::byte* mapped = nullptr;
    VkDeviceSize offset = 0;
};

// A block of the constant ring, as a UNIFORM_BUFFER_DYNAMIC binds one.
struct ConstantRange
{
    bool isValid() const { return buffer != VK_NULL_HANDLE; }

    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;

    // The block rounded up to std140's multiple of 16, not its byte count.
    VkDeviceSize range = 0;
};

struct BufferUse
{
    VkPipelineStageFlags2 stage = VK_PIPELINE_STAGE_2_NONE;
    VkAccessFlags2 access = VK_ACCESS_2_NONE;

    bool operator==(const BufferUse& other) const
    {
        return stage == other.stage && access == other.access;
    }
};

inline constexpr auto bufferTransferRead =
    BufferUse {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT};
inline constexpr auto bufferTransferWrite =
    BufferUse {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};
inline constexpr auto bufferShaderRead =
    BufferUse {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT};
inline constexpr auto bufferShaderWrite =
    BufferUse {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
               VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT};
inline constexpr auto bufferIndirectRead = BufferUse {
    VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT};

inline constexpr auto bufferVertexRead = BufferUse {
    VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT, VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT};
inline constexpr auto bufferIndexRead =
    BufferUse {VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT, VK_ACCESS_2_INDEX_READ_BIT};

inline constexpr auto bufferGraphicsRead = BufferUse {
    VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
    VK_ACCESS_2_SHADER_STORAGE_READ_BIT};

// One recording in flight: a command pool and its buffer, plus the transient
// storage its commands reference. Reusable once completionValue has passed.
struct CommandContext
{
    struct UploadChunk
    {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        std::byte* mapped = nullptr;
        std::size_t capacity = 0;
        std::size_t used = 0;
    };

    // Only sound once the recording's completion value has passed.
    void rewindUploads();

    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer buffer = VK_NULL_HANDLE;

    // Zero for a recording that has not been submitted.
    std::uint64_t completionValue = 0;

    VulkanContext* context = nullptr;

    Vector<UploadChunk> uploads;
    int uploadCursor = 0;

    Vector<VkDescriptorPool> descriptorPools;
    int descriptorCursor = 0;

    Vector<int> stagingTaken;
    Vector<int> readbackTaken;
    Vector<int> constantsTaken;

    // A buffer first touched under a new id needs no barrier.
    std::uint64_t recordingId = 0;

    // The images whose deferred initial transition this recording carries, so
    // that discarding it owes them again.
    Vector<VulkanTextureData*> settledImages;
};

// What the driver cannot be asked to do, found by driver when the device is
// picked. EACP_VK_QUIRKS=1 sets every flag without asking.
struct DriverQuirks
{
    // Building any acceleration structure, even one triangle, crashes inside
    // vkCmdBuildAccelerationStructuresKHR: lavapipe's radix sort assumes
    // 8-wide subgroups, and llvmpipe's are 4 wide with 128-bit vectors
    // (aarch64's NEON; Mesa 25.2.8 to 26.2.7). VulkanShared::supportsRayQueries
    // is then false, so every structure and program takes the compute
    // fallback. See detectsNarrowSubgroupBuildCrash.
    bool accelerationBuildsAssumeWideSubgroups = false;
};

// The binary semaphores a swapchain frame's submission carries. Of a frame that
// flushes, only the first submission waits and only the last signals.
struct SubmitSync
{
    bool isEmpty() const
    {
        return wait == VK_NULL_HANDLE && signal == VK_NULL_HANDLE;
    }

    VkSemaphore wait = VK_NULL_HANDLE;
    VkSemaphore signal = VK_NULL_HANDLE;
};

struct VulkanRenderPassKey
{
    bool operator==(const VulkanRenderPassKey& other) const = default;

    int colorCount = 1;
    std::array<VkFormat, maxColorAttachments> colorFormats {};
    std::array<VkAttachmentLoadOp, maxColorAttachments> colorLoads {};
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    VkAttachmentStoreOp colorStore = VK_ATTACHMENT_STORE_OP_STORE;
    bool colorResolve = false;

    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    bool stencil = false;
    VkAttachmentLoadOp depthLoad = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    VkAttachmentStoreOp depthStore = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    bool depthResolve = false;
};

// A framebuffer dies with the first of its views: a destroyed view's handle can be
// reused.
class VulkanRenderPassCache
{
public:
    VkRenderPass get(VkDevice device, const VulkanRenderPassKey& key);

    // `views` in the render pass's attachment order.
    VkFramebuffer getFramebuffer(VkDevice device,
                                 VkRenderPass renderPass,
                                 const Vector<VkImageView>& views,
                                 std::uint32_t width,
                                 std::uint32_t height,
                                 std::uint32_t layers = 1);

    void forgetView(VkDevice device, VkImageView view);

    void destroyAll(VkDevice device);

private:
    struct RenderPassEntry
    {
        VulkanRenderPassKey key;
        VkRenderPass renderPass = VK_NULL_HANDLE;
    };

    struct FramebufferEntry
    {
        VkRenderPass renderPass = VK_NULL_HANDLE;
        Vector<VkImageView> views;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t layers = 1;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
    };

    Threads::Mutex mutex;
    Vector<RenderPassEntry> renderPasses;
    Vector<FramebufferEntry> framebuffers;
};

struct PipelineLayouts
{
    bool isValid() const { return pipelineLayout != VK_NULL_HANDLE; }

    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
};

// The process-wide half. Created on first use by getVulkanShared().
class VulkanShared
{
public:
    VulkanShared();
    ~VulkanShared();

    VulkanShared(const VulkanShared&) = delete;
    VulkanShared& operator=(const VulkanShared&) = delete;

    bool isValid() const { return device != VK_NULL_HANDLE && placeholdersReady; }

    VkInstance getInstance() const { return instance; }
    VkPhysicalDevice getPhysicalDevice() const { return physicalDevice; }
    VkDevice getDevice() const { return device; }
    VkQueue getQueue() const { return queue; }
    std::uint32_t getQueueFamily() const { return queueFamily; }
    VmaAllocator getAllocator() const { return allocator; }

    const std::string& getAdapterName() const { return adapterName; }
    const DriverQuirks& getDriverQuirks() const { return quirks; }

    const VkPhysicalDeviceProperties& getProperties() const { return properties; }
    const VkPhysicalDeviceFeatures& getFeatures() const { return features; }

    bool supportsTimestamps() const { return timestampsSupported; }

    bool usesRenderPasses() const { return renderPassPath; }

    // False on a device without VK_KHR_synchronization2, or under
    // EACP_VK_LEGACY_SYNC=1: the *2 entry points are then eacp's own, which
    // record and submit through the Vulkan 1.0 calls.
    bool usesSynchronization2() const { return synchronization2Path; }

    // What a declared slot nothing was bound to is given.
    const VulkanPlaceholders& getPlaceholders() const { return placeholders; }

    // Gives the module's declared slots their placeholders, the plain sampler
    // and, for a shadow sampler, the comparing one.
    void fillPlaceholders(VulkanTextureBindings& bindings);

    VulkanRenderPassCache& getRenderPasses() { return renderPasses; }

    VkRenderPass compatibleRenderPass(std::span<const VkFormat> colorFormats,
                                      int samples,
                                      VkFormat depthFormat,
                                      bool stencil);

    void destroyImageView(VkImageView view);

    Spirv::Target getSpirvTarget() const { return spirvTarget; }

    // Whether a multisampled depth image can be resolved for sampling. The spec
    // requires sample zero in both masks, so this only fails on a driver that
    // does not offer the resolve at all.
    bool resolvesDepthBySampleZero() const { return depthResolvesBySampleZero; }

    // Handed to every pipeline creation, and null when the driver refused one.
    VkPipelineCache getPipelineCache() const { return pipelineCache; }

    // Whether the surface and swapchain extensions came up. Says nothing about a
    // particular surface, which vkGetPhysicalDeviceSurfaceSupportKHR answers.
    bool supportsPresentation() const { return presentationSupported; }

    // Nanoseconds per timestamp tick.
    float getTimestampPeriod() const { return properties.limits.timestampPeriod; }

    const PipelineLayouts& getComputeLayouts() const { return computeLayouts; }

    const PipelineLayouts& getRenderLayouts() const { return renderLayouts; }

    // Serialises vkQueueSubmit; the queue is shared by every Device.
    Threads::Mutex& getQueueMutex() { return queueMutex; }

    // Enabled at device creation wherever the device offers it.
    bool supportsSamplerAnisotropy() const;

    // Several records per vkCmdDrawIndirect, and a non-zero firstInstance in a
    // record; each enabled wherever the device offers it.
    bool supportsMultiDrawIndirect() const;

    // vkCmdDrawIndirectCount: the Vulkan 1.2 feature on the core floor, the
    // VK_KHR_draw_indirect_count extension below it.
    bool supportsIndirectCount() const;

    // An occlusion query that counts samples exactly, VK_QUERY_CONTROL_PRECISE_BIT;
    // enabled wherever the device offers it.
    bool supportsPreciseOcclusionQueries() const;

    // gl_Layer from a vertex shader: shaderOutputLayer on the core floor,
    // VK_EXT_shader_viewport_index_layer below it.
    bool supportsLayeredRendering() const;

    // f16 arithmetic and f16 storage buffers: shaderFloat16 with
    // storageBuffer16BitAccess, the Vulkan 1.2/1.1 features on the core floor
    // and VK_KHR_shader_float16_int8 with VK_KHR_16bit_storage below it.
    bool supportsShaderFloat16() const;

    // A fragment stage run per sample (SampleRateShading): sampleRateShading,
    // enabled wherever the device offers it.
    bool supportsSampleRateShading() const;

    // Acceleration structures and inline ray queries: VK_KHR_acceleration_structure,
    // VK_KHR_ray_query and VK_KHR_deferred_host_operations with the
    // accelerationStructure, rayQuery and bufferDeviceAddress features, on a
    // device that takes SPIR-V 1.4 - the core floor, or VK_KHR_spirv_1_4 below
    // it, where buffer addresses are VK_KHR_buffer_device_address's and
    // VK_EXT_descriptor_indexing comes too. Enabled wherever all of it is
    // offered, on a driver whose builds are trusted
    // (DriverQuirks::accelerationBuildsAssumeWideSubgroups), and never a reason
    // to refuse a device.
    bool supportsRayQueries() const { return rayQueriesSupported; }

    // What a build's scratch address is rounded to; zero without ray queries.
    VkDeviceSize getScratchAlignment() const { return scratchAlignment; }

    // What every buffer a build may read is created with on top of its own
    // usage: a device address and acceleration-structure build input, where
    // ray queries are on, and nothing otherwise.
    VkBufferUsageFlags getBuildInputUsage() const;

    // Null before the device came up.
    VkSampler getSampler(const TextureSampling& sampling) const;

    // Writes the pipeline cache to disk. getVulkanShared() never destroys its
    // object, so it calls this from an exit handler instead.
    void savePipelineCache() const;

private:
    void createAll();
    bool createInstance();
    bool selectPhysicalDevice();
    bool createDevice();
    bool createAllocator();
    bool createComputeLayouts();
    bool createRenderLayouts();
    void createDebugMessenger();

    // Silent, as savePipelineCache is: a cache that could not be read, written
    // or created only costs the compile it would have saved.
    void createPipelineCache();

    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t queueFamily = 0;
    VmaAllocator allocator = nullptr;

    VkPhysicalDeviceProperties properties = {};
    VkPhysicalDeviceFeatures features = {};
    std::string adapterName = "no Vulkan device";
    DriverQuirks quirks;
    bool timestampsSupported = false;
    bool coreFloor = false;
    bool renderPassPath = false;
    bool synchronization2Path = false;
    Spirv::Target spirvTarget = Spirv::Target::vulkan13Spirv16;
    VulkanRenderPassCache renderPasses;
    bool depthResolvesBySampleZero = false;
    bool indirectCountSupported = false;
    bool layeredRenderingSupported = false;
    bool shaderFloat16Supported = false;
    bool rayQueriesSupported = false;
    VkDeviceSize scratchAlignment = 0;

    VkPipelineCache pipelineCache = VK_NULL_HANDLE;

    bool surfaceExtensionsEnabled = false;
    bool presentationSupported = false;

    PipelineLayouts computeLayouts;
    PipelineLayouts renderLayouts;

    Threads::Mutex queueMutex;

    VulkanPlaceholders placeholders {queueMutex};
    bool placeholdersReady = false;

    // One per samplingIndex, in that order.
    VkSampler samplers[samplingConfigurations] = {};
};

VulkanShared& getVulkanShared();

class VulkanContext
{
public:
    VulkanContext();
    ~VulkanContext();

    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;

    bool isValid() const { return timeline != VK_NULL_HANDLE; }

    VkDevice getDevice() const { return getVulkanShared().getDevice(); }
    VmaAllocator getAllocator() const { return getVulkanShared().getAllocator(); }
    VkQueue getQueue() const { return getVulkanShared().getQueue(); }

    // Owned by the caller until submit() or discard(). Callable only from the
    // thread that constructed the Device this context belongs to.
    CommandContext* acquire();

    // The recording an upload joins; its bytes cannot be read back until it
    // submits.
    void setOpenRecording(CommandContext* commands) { openRecording = commands; }
    CommandContext* getOpenRecording() const { return openRecording; }

    // Null while a render pass instance is running, a copy inside
    // vkCmdBeginRendering being illegal.
    CommandContext* getRecordingForCopy() const
    {
        return renderPassOpen ? nullptr : openRecording;
    }

    void setRenderPassOpen(bool open) { renderPassOpen = open; }
    bool isRenderPassOpen() const { return renderPassOpen; }

    // An image no upload wrote is in UNDEFINED, which nothing may be bound at,
    // so it needs one barrier into its resting layout. Recording it here rather
    // than at creation costs a burst of such textures one submission instead of
    // one each: acquire() drains the queue onto the front of the next recording,
    // which is before anything that recording could bind or copy them.
    void deferImageSettle(VulkanTextureData& data);
    void cancelImageSettle(VulkanTextureData& data);

    // Returns the timeline value the submission signals, zero if nothing was
    // submitted. Same thread rule as acquire().
    std::uint64_t submit(CommandContext* commands, const SubmitSync& sync = {});

    void discard(CommandContext* commands);

    std::uint64_t lastSubmitted() const { return lastSubmittedValue; }

    // For the tests: how many recordings this context has submitted.
    std::uint64_t submissionCount() const { return submissions; }

    bool hasCompleted(std::uint64_t value) const;
    void waitFor(std::uint64_t value);
    void waitIdle();

    // Fires inline if `value` has passed, else from a poll on the event loop.
    void notifyWhenCompleted(std::uint64_t value, Callback done);

    ConstantRange uploadConstants(CommandContext& commands,
                                  const void* data,
                                  std::size_t bytes);

    UploadRange allocateUpload(CommandContext& commands, std::size_t bytes);

    // Owned by the pool, and returned to it once `commands` completes.
    VkBuffer acquireStagingBuffer(CommandContext& commands,
                                  std::size_t bytes,
                                  std::byte*& mapped);

    VkBuffer acquireReadbackBuffer(CommandContext& commands,
                                   std::size_t bytes,
                                   std::byte*& mapped);

    // Valid until the recording is recycled.
    VkDescriptorSet allocateDescriptorSet(CommandContext& commands,
                                          VkDescriptorSetLayout layout);

    // Runs `destroy` once the GPU is done and no recording is open.
    void deferRelease(Callback destroy);

    void deferReleaseBuffer(VkBuffer buffer, VmaAllocation allocation);

    // A host-visible, coherent buffer mapped for its whole life; cached where
    // it is read back. Released with deferReleaseBuffer.
    bool makeHostBuffer(std::size_t bytes,
                        VkBufferUsageFlags usage,
                        bool readBack,
                        VkBuffer& buffer,
                        VmaAllocation& allocation,
                        std::byte*& mapped);

    // Follows the main thread rather than the one that constructed this.
    void followMainThread() { mainThreadOwned = true; }

private:
    // A makeHostBuffer result.
    struct HostBuffer
    {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        std::byte* mapped = nullptr;
    };

    using ConstantPage = FencedPools::Page<HostBuffer>;
    using PooledBuffer = FencedPools::Slot<HostBuffer>;

    // `stamped` marks the ones a completion value has been worked out for.
    struct Retired
    {
        Callback destroy;
        std::uint64_t fenceValue = 0;
        bool stamped = false;
    };

    struct PendingCompletion
    {
        std::uint64_t completionValue = 0;
        Callback done;
    };

    void createAll();
    void releaseAll();
    void purgeRetired();
    void pollCompletions();
    void stopCompletionPollAtShutdown();
    void stopCompletionPoll();
    void reportFailedRecording() const;

    void assertOwningThread() const;

    void recordDeferredSettles(CommandContext& commands);
    void requeueDeferredSettles(CommandContext& commands);

    CommandContext::UploadChunk* uploadRoomFor(CommandContext& commands,
                                               std::size_t bytes);

    ConstantPage* pageFor(CommandContext& commands, std::size_t bytes);

    VkBuffer acquirePooled(Vector<PooledBuffer>& pool,
                           Vector<int>& taken,
                           std::size_t bytes,
                           VkBufferUsageFlags usage,
                           bool readBack,
                           std::byte*& mapped);

    // `freeAt` is 0 for a recording that never reached the GPU.
    void returnStaging(CommandContext& commands, std::uint64_t freeAt);
    void returnConstantPages(CommandContext& commands, std::uint64_t freeAt);

    void destroyPool(Vector<PooledBuffer>& pool);

    std::uint64_t owningThreadId = 0;
    bool mainThreadOwned = false;

    // Signalled by every submit, one value higher each time.
    VkSemaphore timeline = VK_NULL_HANDLE;
    std::uint64_t nextValue = 1;
    std::uint64_t lastSubmittedValue = 0;
    std::uint64_t submissions = 0;
    std::uint64_t recordingCounter = 0;

    OwnedVector<CommandContext> pool;
    Vector<CommandContext*> available;
    CommandContext* openRecording = nullptr;
    bool renderPassOpen = false;

    // Only ever non-empty while no recording is open, so nothing can bind an
    // image that is still waiting here.
    Vector<VulkanTextureData*> pendingSettles;

    Vector<ConstantPage> constantPages;
    Vector<PooledBuffer> staging;
    Vector<PooledBuffer> readback;
    Vector<Retired> retired;

    static constexpr int completionPollHz = 240;

    Vector<PendingCompletion> pendingCompletions;
    std::optional<Threads::Timer> completionPoll;

    // The poll's thread would outlive the event loop in a context never
    // destroyed, as the shared Device's is, so the shutdown pass stops it.
    std::shared_ptr<VulkanContext*> lifetime =
        std::make_shared<VulkanContext*>(this);
    bool completionPollStopRegistered = false;
};

// A resource does not cross Devices.
VulkanContext& getVulkanContext(const Device& device);
} // namespace eacp::GPU
