#include "NativeChildSurface.h"

namespace eacp::Graphics
{

float NativeChildSurface::backingScale() const
{
    reportedScale = currentBackingScale();
    return reportedScale;
}

void NativeChildSurface::reportBackingScale()
{
    auto scale = currentBackingScale();

    if (scale == reportedScale)
        return;

    auto seenBefore = reportedScale > 0.f;
    reportedScale = scale;

    if (seenBefore)
        onBackingScaleChanged(scale);
}

} // namespace eacp::Graphics
