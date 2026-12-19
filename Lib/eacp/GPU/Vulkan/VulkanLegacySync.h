#pragma once

#include <volk.h>

namespace eacp::GPU
{
// A stage only synchronization2 has maps to the legacy stage containing it.
VkPipelineStageFlags convertToLegacyStages(VkPipelineStageFlags2 stages);

// NONE becomes TOP_OF_PIPE as a source and BOTTOM_OF_PIPE as a destination.
VkPipelineStageFlags convertToLegacySourceStages(VkPipelineStageFlags2 stages);
VkPipelineStageFlags convertToLegacyDestinationStages(VkPipelineStageFlags2 stages);

VkAccessFlags convertToLegacyAccess(VkAccessFlags2 access);

// Replaces volk's vkCmdPipelineBarrier2, vkCmdWriteTimestamp2 and
// vkQueueSubmit2 with Vulkan 1.0 versions; call once the device is loaded.
void installLegacySynchronization();
} // namespace eacp::GPU
