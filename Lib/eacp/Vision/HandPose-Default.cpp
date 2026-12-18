#include "HandPoseNative.h"

namespace eacp::Vision::Native
{
bool isAvailable()
{
    return false;
}

PendingDetection prepare(const Cameras::CameraFrame&)
{
    return [](const HandPoseOptions&) { return HandPoseResult {}; };
}

HandPoseResult detect(const Graphics::Image&, const HandPoseOptions&)
{
    return {};
}
} // namespace eacp::Vision::Native
