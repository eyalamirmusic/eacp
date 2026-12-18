#pragma once

#include "HandPose.h"

// Backends return positions top-left origin, in the buffer's own orientation.
namespace eacp::Vision::Native
{
bool isAvailable();

// Runs later, on a pool thread.
using PendingDetection = std::function<HandPoseResult(const HandPoseOptions&)>;

// Retains the frame's native buffer, so it outlives the frame callback.
PendingDetection prepare(const Cameras::CameraFrame& frame);

HandPoseResult detect(const Graphics::Image& image, const HandPoseOptions& options);
} // namespace eacp::Vision::Native
