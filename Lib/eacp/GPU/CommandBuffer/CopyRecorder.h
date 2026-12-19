#pragma once

#include "CopyPlan.h"

namespace eacp::GPU
{
// `recording` is what Frame/CommandBuffer::nativeRecording return; null
// records nothing.
void recordCopy(void* recording, const TextureCopyPlan& plan);
void recordCopy(void* recording, const BufferCopyPlan& plan);
void recordCopyToTexture(void* recording, const BufferTextureCopyPlan& plan);
void recordCopyToBuffer(void* recording, const BufferTextureCopyPlan& plan);

// Only for a texture planMipGeneration passed.
void recordMipGeneration(void* recording, const Texture& texture);
} // namespace eacp::GPU
