#pragma once

#include "AccelerationStructure.h"

namespace eacp::GPU
{
// `recording` is what Frame::nativeRecording hands out; null records nothing.
// Call only after canBuild or canRefit has passed.
void recordBuild(void* recording,
                 BottomLevelAccelerationStructure& structure,
                 bool refit);

void recordBuild(void* recording,
                 TopLevelAccelerationStructure& structure,
                 std::span<const AccelerationStructureInstance> instances,
                 bool refit);
} // namespace eacp::GPU
