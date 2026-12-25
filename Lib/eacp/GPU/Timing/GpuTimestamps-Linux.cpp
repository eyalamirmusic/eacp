#include "GpuTimestamps.h"
#include "TimestampQueries.h"

#include "../Device/Device.h"
#include "../Vulkan/VulkanTypes.h"

namespace eacp::GPU
{
struct GpuTimestamps::Native
{
    struct Slot
    {
        VkQueryPool pool = VK_NULL_HANDLE;
        std::uint64_t completionValue = 0;
        bool submitted = false;
    };

    void ensureCreated(GPU::Device& owner)
    {
        if (tried)
            return;

        tried = true;

        auto& context = getVulkanContext(owner);

        if (!context.isValid() || !getVulkanShared().supportsTimestamps())
            return;

        owningContext = &context;
        device = context.getDevice();
        nanosecondsPerTick = getVulkanShared().getTimestampPeriod();

        VkQueryPoolCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        info.queryType = VK_QUERY_TYPE_TIMESTAMP;
        info.queryCount = static_cast<std::uint32_t>(TimestampQueries::perSlot);

        for (auto& slot: slots)
            if (vkCreateQueryPool(device, &info, nullptr, &slot.pool) != VK_SUCCESS)
                return;

        supported = nanosecondsPerTick > 0.f;
    }

    ~Native()
    {
        if (owningContext == nullptr)
            return;

        for (auto& slot: slots)
        {
            if (slot.pool == VK_NULL_HANDLE)
                continue;

            auto destroyPool = [device = device, pool = slot.pool]
            { vkDestroyQueryPool(device, pool, nullptr); };
            owningContext->deferRelease(destroyPool);
        }
    }

    Array<Slot, slotCount> slots;

    VulkanContext* owningContext = nullptr;

    VkDevice device = VK_NULL_HANDLE;

    float nanosecondsPerTick = 0.f;

    bool supported = false;
    bool tried = false;
};

GpuTimestamps::GpuTimestamps() = default;
GpuTimestamps::~GpuTimestamps() = default;

bool GpuTimestamps::isSupported() const
{
    return impl->supported;
}

void GpuTimestamps::beginSlot(int slot, Device& device)
{
    impl->ensureCreated(device);

    if (!impl->supported)
        return;

    impl->slots[slot].submitted = false;
}

void GpuTimestamps::beginRecording(int slot, void* nativeCommandBuffer)
{
    if (!impl->supported)
        return;

    auto commandBuffer = static_cast<VkCommandBuffer>(nativeCommandBuffer);

    if (commandBuffer == VK_NULL_HANDLE)
        return;

    auto& entry = impl->slots[slot];

    vkCmdResetQueryPool(commandBuffer,
                        entry.pool,
                        0,
                        static_cast<std::uint32_t>(TimestampQueries::perSlot));

    vkCmdWriteTimestamp2(commandBuffer,
                         VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
                         entry.pool,
                         static_cast<std::uint32_t>(TimestampQueries::frameStart));
}

void* GpuTimestamps::nativeSamples(int slot) const
{
    if (!impl->supported)
        return nullptr;

    return impl->slots[slot].pool;
}

bool GpuTimestamps::endSlot(int slot, int, void* nativeCommandBuffer)
{
    if (!impl->supported)
        return false;

    auto commandBuffer = static_cast<VkCommandBuffer>(nativeCommandBuffer);

    if (commandBuffer == VK_NULL_HANDLE)
        return false;

    vkCmdWriteTimestamp2(commandBuffer,
                         VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT,
                         impl->slots[slot].pool,
                         static_cast<std::uint32_t>(TimestampQueries::frameEnd));

    return true;
}

void GpuTimestamps::noteSubmitted(int slot, std::uint64_t completionValue)
{
    if (!impl->supported)
        return;

    impl->slots[slot].completionValue = completionValue;
    impl->slots[slot].submitted = true;
}

bool GpuTimestamps::isSlotComplete(int slot, const Device& device) const
{
    const auto& entry = impl->slots[slot];

    return entry.submitted
           && getVulkanContext(device).hasCompleted(entry.completionValue);
}

double GpuTimestamps::resolveSlot(int slot, int passCount, PassActivity* activity)
{
    const auto& entry = impl->slots[slot];

    if (!impl->supported || entry.pool == VK_NULL_HANDLE)
        return 0.0;

    struct QueryResult
    {
        std::uint64_t value = 0;
        std::uint64_t available = 0;
    };

    QueryResult results[TimestampQueries::perSlot] = {};

    const auto status = vkGetQueryPoolResults(
        impl->device,
        entry.pool,
        0,
        static_cast<std::uint32_t>(TimestampQueries::perSlot),
        sizeof(results),
        results,
        sizeof(QueryResult),
        VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);

    if (status != VK_SUCCESS && status != VK_NOT_READY)
        return 0.0;

    std::uint64_t ticks[TimestampQueries::perSlot] = {};

    for (auto index = 0; index < TimestampQueries::perSlot; ++index)
        if (results[index].available != 0)
            ticks[index] = results[index].value;

    if (TimestampQueries::wroteNone(ticks))
        impl->supported = false;

    const auto millisecondsPerTick =
        static_cast<double>(impl->nanosecondsPerTick) / 1'000'000.0;

    return TimestampQueries::resolve(
        ticks, passCount, millisecondsPerTick, activity);
}
} // namespace eacp::GPU
