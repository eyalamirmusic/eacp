#pragma once

#include "HandPose.h"

// What a platform backend supplies: HandPose-Apple.mm (Vision) or
// HandPose-Default.cpp (none). Positions come back top-left origin in the
// buffer's own orientation; HandPose.cpp turns them upright.
namespace eacp::Vision::Native
{
bool isAvailable();

// A detection held past the call that made it, run later on a pool thread.
using PendingDetection = std::function<HandPoseResult(const HandPoseOptions&)>;

// Holds on to the frame's pixels (retains its native buffer) so they outlive
// the camera's frame callback.
PendingDetection prepare(const Cameras::CameraFrame& frame);

HandPoseResult detect(const Graphics::Image& image, const HandPoseOptions& options);
} // namespace eacp::Vision::Native
