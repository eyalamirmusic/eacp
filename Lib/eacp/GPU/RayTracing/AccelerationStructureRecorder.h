#pragma once

#include "AccelerationStructure.h"

namespace eacp::GPU
{
// Each backend's half of a build or a refit, recorded onto `recording`: the
// id<MTLCommandBuffer> on Metal, the CommandContext* on D3D12 and Vulkan, as
// Frame::nativeRecording and CommandBuffer::nativeRecording hand them out.
// Null records nothing. canBuild or canRefit has already passed. The backend
// owns the scratch memory and the barriers that order the build after what
// wrote its inputs and before the passes that trace it.
void recordBuild(void* recording,
                 BottomLevelAccelerationStructure& structure,
                 bool refit);

void recordBuild(void* recording,
                 TopLevelAccelerationStructure& structure,
                 std::span<const AccelerationStructureInstance> instances,
                 bool refit);
} // namespace eacp::GPU
