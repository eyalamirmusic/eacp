#include "HandPoseNative.h"

// Every platform without Vision: no backend, so every detection answers at
// once with an empty, unsupported result.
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
